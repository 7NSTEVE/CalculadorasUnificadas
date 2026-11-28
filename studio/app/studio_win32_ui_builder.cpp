#include "studio_win32_ui_builder.hpp"

namespace DocStudio::App {

namespace {

ToolbarZone ParseToolbarZone(const std::string& z) noexcept {
    if (z == "Leading")           return ToolbarZone::Leading;
    if (z == "CenterTools")       return ToolbarZone::CenterTools;
    if (z == "CenterInk")         return ToolbarZone::CenterInk;
    if (z == "CenterHub")         return ToolbarZone::CenterHub;
    if (z == "TrailingUtility")   return ToolbarZone::TrailingUtility;
    if (z == "TrailingProminent") return ToolbarZone::TrailingProminent;
    if (z == "StatusZoom")        return ToolbarZone::StatusZoom;
    return ToolbarZone::CenterTools;
}

UiGlass::IconId ParseIconId(const std::string& name) noexcept {
    using UiGlass::IconId;
    if (name == "SidebarLeft")     return IconId::SidebarLeft;
    if (name == "FolderOpen")      return IconId::FolderOpen;
    if (name == "PdfPages")        return IconId::PdfPages;
    if (name == "InfiniteCanvas")  return IconId::InfiniteCanvas;
    if (name == "HandPan")         return IconId::HandPan;
    if (name == "PenTool")         return IconId::PenTool;
    if (name == "HighlighterTool") return IconId::HighlighterTool;
    if (name == "EraserTool")      return IconId::EraserTool;
    if (name == "LassoTool")       return IconId::LassoTool;
    if (name == "ShapeRect")       return IconId::ShapeRect;
    if (name == "ShapeArrow")      return IconId::ShapeArrow;
    if (name == "TextMath")        return IconId::TextMath;
    if (name == "LaserTool")       return IconId::LaserTool;
    if (name == "CropTool")        return IconId::CropTool;
    if (name == "SnapMagnet")      return IconId::SnapMagnet;
    if (name == "Undo")            return IconId::Undo;
    if (name == "Redo")            return IconId::Redo;
    if (name == "StemAtom")        return IconId::StemAtom;
    if (name == "StudySparkles")   return IconId::StudySparkles;
    if (name == "AcademicCap")     return IconId::AcademicCap;
    if (name == "Search")          return IconId::Search;
    if (name == "CompareGrid")     return IconId::CompareGrid;
    if (name == "SlidersGlass")    return IconId::SlidersGlass;
    if (name == "InspectorRight")  return IconId::InspectorRight;
    if (name == "MoreEllipsis")    return IconId::MoreEllipsis;
    if (name == "ShareExport")     return IconId::ShareExport;
    if (name == "ZoomOut")         return IconId::ZoomOut;
    if (name == "ZoomIn")          return IconId::ZoomIn;
    return IconId::Document;
}

void AppendNodeRecursive(
    HMENU hMenu,
    const CuadernU::Core::ElementoUi& node,
    const StudioAppState* st,
    UINT& nextDynId,
    std::unordered_map<UINT, std::string>* dynMap)
{
    using namespace CuadernU::Core;
    const auto& ses = st->parity.Sesion();
    const auto& regCmds = st->parity.Comandos();

    if (node.visible && !node.visible(ses)) return;

    if (node.tipo == TipoElementoUi::Separador) {
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        return;
    }

    const std::string lblUtf8 = node.etiquetaDinamicaEs ? node.etiquetaDinamicaEs(ses) : node.etiquetaEs;
    const std::wstring lblW = Utf8ToWide(lblUtf8);

    if (node.tipo == TipoElementoUi::Submenu) {
        HMENU sub = CreatePopupMenu();
        for (const auto& child : node.hijos) {
            AppendNodeRecursive(sub, child, st, nextDynId, dynMap);
        }
        if (GetMenuItemCount(sub) > 0) {
            AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), lblW.c_str());
        } else {
            DestroyMenu(sub);
        }
        return;
    }

    if (node.tipo == TipoElementoUi::Accion) {
        const auto* cmd = regCmds.BuscarPorId(node.commandId);
        if (!cmd) return;
        if (!st->showExperimental && cmd->madurez == Madurez::Experimental) return;

        UINT flags = MF_STRING;
        if (node.marcado && node.marcado(ses)) flags |= MF_CHECKED;
        if (node.habilitado && !node.habilitado(ses)) flags |= MF_GRAYED;

        UINT winId = cmd->legacyCmdId;
        if (winId == 0) {
            winId = nextDynId++;
            if (dynMap) (*dynMap)[winId] = cmd->id;
        }
        AppendMenuW(hMenu, flags, winId, lblW.c_str());
    }
}

void CleanupMenuSeparators(HMENU menu) {
    if (!menu) return;
    for (int i = GetMenuItemCount(menu) - 1; i >= 0; --i) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_SUBMENU;
        if (GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &mii) && mii.hSubMenu) {
            CleanupMenuSeparators(mii.hSubMenu);
            if (GetMenuItemCount(mii.hSubMenu) == 0) {
                DeleteMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
            }
        }
    }
    bool prevSep = true;
    for (int i = 0; i < GetMenuItemCount(menu);) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_FTYPE;
        const bool isSep = GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &mii) && (mii.fType & MFT_SEPARATOR);
        if (isSep && prevSep) {
            DeleteMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
            continue;
        }
        prevSep = isSep;
        ++i;
    }
    const int n = GetMenuItemCount(menu);
    if (n > 0) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_FTYPE;
        if (GetMenuItemInfoW(menu, static_cast<UINT>(n - 1), TRUE, &mii) && (mii.fType & MFT_SEPARATOR)) {
            DeleteMenu(menu, static_cast<UINT>(n - 1), MF_BYPOSITION);
        }
    }
}

} // namespace

HMENU BuildWin32MenuFromRegistry(
    StudioAppState* st,
    const std::string& surfaceId,
    std::unordered_map<UINT, std::string>* outDynamicCmdMap)
{
    HMENU menu = CreatePopupMenu();
    if (!st) return menu;
    SyncGuiToParity(st);
    const auto* surf = st->parity.Interfaz().BuscarSuperficie(surfaceId);
    if (!surf) return menu;
    UINT nextDyn = 62000u;
    for (const auto& child : surf->hijos) {
        AppendNodeRecursive(menu, child, st, nextDyn, outDynamicCmdMap);
    }
    CleanupMenuSeparators(menu);
    return menu;
}

void RebuildToolbarButtonsFromRegistry(StudioAppState* st) {
    if (!st) return;
    st->buttons.clear();
    const auto* bar = st->parity.Interfaz().BuscarSuperficie("barra.principal");
    if (!bar) return;
    st->buttons.reserve(bar->hijos.size());
    for (const auto& item : bar->hijos) {
        const auto* cmd = st->parity.Comandos().BuscarPorId(item.commandId);
        if (!cmd || cmd->legacyCmdId == 0) continue;
        ToolbarBtn b{};
        b.id = cmd->legacyCmdId;
        b.labelOwned = Utf8ToWide(item.etiquetaEs);
        b.label = nullptr; // pointer bound below after vector finishes reallocating
        b.width = item.anchoPx;
        b.zone = ParseToolbarZone(item.zonaBarra);
        b.icon = ParseIconId(item.icono);
        b.hasIcon = item.tieneIcono;
        b.hasLabel = item.tieneEtiqueta;
        b.accent = item.acento;
        b.isSwatch = item.esMuestraColor;
        const std::uint32_t rgb = item.colorMuestraRgb;
        b.swatchColor = RGB((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu);
        b.visible = true;
        st->buttons.push_back(std::move(b));
    }
    for (auto& b : st->buttons) {
        b.label = b.labelOwned.c_str();
    }
}

void SyncPaletteFromRegistry(StudioAppState* st) {
    if (!st) return;
    st->parity.Comandos().PoblarPaletaComandos(st->commandPalette, st->showExperimental);
    if (!st->showExperimental && Experimental::IsExperimentalDbView(st->activeDbViewCycle)) {
        st->activeDbViewCycle = 0;
    }
}

} // namespace DocStudio::App
