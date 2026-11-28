#include "whiteboard_and_geometry.hpp"
#include "cudoc_v2/cudoc_v2.hpp"
#include "image_processing.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace DocStudio::WhiteboardGeometry {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<AnnotationObject>* GetMutableObjects(DocumentModel& doc, ObjectTarget target) {
    if (target.isCanvas) return nullptr;
    if (target.pageIndex < doc.Pages().size()) return &doc.MutablePages()[target.pageIndex].objects;
    return nullptr;
}

AnnotationObject* FindObjMut(DocumentModel& doc, ObjectTarget target, std::uint64_t id) {
    if (target.isCanvas) return doc.FindCanvasObjectMutable(id);
    if (target.pageIndex < doc.Pages().size()) return doc.FindPageObjectMutable(target.pageIndex, id);
    return nullptr;
}

// Solves A * x = b for an 8x8 linear system using Gaussian elimination with partial pivoting.
bool SolveLinear8x8(double A[8][8], double b[8], double x[8]) {
    for (int col = 0; col < 8; ++col) {
        int pivot = col;
        double maxAbs = std::abs(A[col][col]);
        for (int r = col + 1; r < 8; ++r) {
            if (std::abs(A[r][col]) > maxAbs) {
                maxAbs = std::abs(A[r][col]);
                pivot = r;
            }
        }
        if (maxAbs < 1e-12) return false;
        if (pivot != col) {
            for (int c = col; c < 8; ++c) std::swap(A[col][c], A[pivot][c]);
            std::swap(b[col], b[pivot]);
        }
        const double invDiag = 1.0 / A[col][col];
        for (int r = col + 1; r < 8; ++r) {
            const double factor = A[r][col] * invDiag;
            A[r][col] = 0.0;
            for (int c = col + 1; c < 8; ++c) {
                A[r][c] -= factor * A[col][c];
            }
            b[r] -= factor * b[col];
        }
    }
    for (int r = 7; r >= 0; --r) {
        double sum = b[r];
        for (int c = r + 1; c < 8; ++c) sum -= A[r][c] * x[c];
        x[r] = sum / A[r][r];
    }
    return true;
}

// Re-projects all anchored children of `parent` from their stored normalized local coordinates
// OR via an affine delta when `anchorInLocalCoords == false`.
void SyncAnchoredChildrenFromParent(
    DocumentModel& doc,
    ObjectTarget target,
    const AnnotationObject& oldParent,
    const AnnotationObject& newParent)
{
    auto updateChild = [&](AnnotationObject& ch) {
        if (ch.anchorObjectId != newParent.id) return;
        if (ch.kind == ObjectKind::InkStroke && !ch.inkPoints.empty()) {
            for (auto& pt : ch.inkPoints) {
                // Map point from oldParent's local normalized frame into newParent's frame!
                // Account for crop delta so non-destructive crop keeps ink fixed on the same photo pixel!
                const DocPoint oldLocal = WorldToObjectLocalNorm(oldParent, { pt.x, pt.y });
                const double oldCropW = (std::max)(0.05, oldParent.imageCrop.right - oldParent.imageCrop.left);
                const double oldCropH = (std::max)(0.05, oldParent.imageCrop.bottom - oldParent.imageCrop.top);
                const double imgU = oldParent.imageCrop.left + oldLocal.x * oldCropW;
                const double imgV = oldParent.imageCrop.top + oldLocal.y * oldCropH;

                const double newCropW = (std::max)(0.05, newParent.imageCrop.right - newParent.imageCrop.left);
                const double newCropH = (std::max)(0.05, newParent.imageCrop.bottom - newParent.imageCrop.top);
                const double newLocalU = (imgU - newParent.imageCrop.left) / newCropW;
                const double newLocalV = (imgV - newParent.imageCrop.top) / newCropH;

                const DocPoint nw = ObjectLocalNormToWorld(newParent, newLocalU, newLocalV);
                pt.x = nw.x;
                pt.y = nw.y;
            }
            ch.RecomputeBounds();
        } else if (ch.kind == ObjectKind::Shape &&
                   (ch.shapeKind == ShapeKind::Line || ch.shapeKind == ShapeKind::Arrow || ch.shapeKind == ShapeKind::Connector)) {
            const DocPoint sLoc = WorldToObjectLocalNorm(oldParent, ch.shapeStart);
            const DocPoint eLoc = WorldToObjectLocalNorm(oldParent, ch.shapeEnd);
            ch.shapeStart = ObjectLocalNormToWorld(newParent, sLoc.x, sLoc.y);
            ch.shapeEnd = ObjectLocalNormToWorld(newParent, eLoc.x, eLoc.y);
            ch.RecomputeBounds();
        } else {
            const DocPoint cLoc = WorldToObjectLocalNorm(oldParent, { ch.bounds.x + ch.bounds.w * 0.5, ch.bounds.y + ch.bounds.h * 0.5 });
            const DocPoint newC = ObjectLocalNormToWorld(newParent, cLoc.x, cLoc.y);
            const double sx = (oldParent.bounds.w > 1e-6) ? (newParent.bounds.w / oldParent.bounds.w) : 1.0;
            const double sy = (oldParent.bounds.h > 1e-6) ? (newParent.bounds.h / oldParent.bounds.h) : 1.0;
            ch.bounds.w *= sx;
            ch.bounds.h *= sy;
            ch.bounds.x = newC.x - ch.bounds.w * 0.5;
            ch.bounds.y = newC.y - ch.bounds.h * 0.5;
            ch.rotationDeg += (newParent.rotationDeg - oldParent.rotationDeg);
        }
    };

    if (target.isCanvas) {
        std::vector<std::uint64_t> childIds;
        for (const auto& o : doc.CanvasObjects()) {
            if (o.anchorObjectId == newParent.id) childIds.push_back(o.id);
        }
        for (std::uint64_t cid : childIds) {
            if (auto* c = doc.FindCanvasObjectMutable(cid)) updateChild(*c);
        }
        doc.RebuildCanvasIndex();
    } else if (auto* objs = GetMutableObjects(doc, target)) {
        for (auto& o : *objs) updateChild(o);
    }
}

} // namespace

// ============================================================================
// A. Page & Infinite Board Geometry
// ============================================================================

double ConvertToPoints(double value, GeometryUnit unit) noexcept {
    switch (unit) {
    case GeometryUnit::Mm:   return value * (72.0 / 25.4);
    case GeometryUnit::Cm:   return value * (72.0 / 2.54);
    case GeometryUnit::Inch: return value * 72.0;
    case GeometryUnit::Px96: return value * (72.0 / 96.0);
    case GeometryUnit::Pt:
    default:                 return value;
    }
}

double ConvertFromPoints(double pt, GeometryUnit unit) noexcept {
    switch (unit) {
    case GeometryUnit::Mm:   return pt * (25.4 / 72.0);
    case GeometryUnit::Cm:   return pt * (2.54 / 72.0);
    case GeometryUnit::Inch: return pt / 72.0;
    case GeometryUnit::Px96: return pt * (96.0 / 72.0);
    case GeometryUnit::Pt:
    default:                 return pt;
    }
}

GeometryUnit ParseGeometryUnit(const std::string& unitUtf8) noexcept {
    const std::string k = ToLowerAscii(unitUtf8);
    if (k == "mm") return GeometryUnit::Mm;
    if (k == "cm") return GeometryUnit::Cm;
    if (k == "in" || k == "inch") return GeometryUnit::Inch;
    if (k == "px") return GeometryUnit::Px96;
    return GeometryUnit::Pt;
}

bool LookupPaperPresetPt(const std::string& presetIdUtf8, double& outWidthPt, double& outHeightPt) noexcept {
    const std::string k = ToLowerAscii(presetIdUtf8);
    if (k == "a3")         { outWidthPt = ConvertToPoints(297.0, GeometryUnit::Mm); outHeightPt = ConvertToPoints(420.0, GeometryUnit::Mm); return true; }
    if (k == "a4")         { outWidthPt = ConvertToPoints(210.0, GeometryUnit::Mm); outHeightPt = ConvertToPoints(297.0, GeometryUnit::Mm); return true; }
    if (k == "a5")         { outWidthPt = ConvertToPoints(148.0, GeometryUnit::Mm); outHeightPt = ConvertToPoints(210.0, GeometryUnit::Mm); return true; }
    if (k == "b5")         { outWidthPt = ConvertToPoints(176.0, GeometryUnit::Mm); outHeightPt = ConvertToPoints(250.0, GeometryUnit::Mm); return true; }
    if (k == "letter" || k == "carta")   { outWidthPt = 612.0; outHeightPt = 792.0; return true; }
    if (k == "legal" || k == "oficio")   { outWidthPt = 612.0; outHeightPt = 1008.0; return true; }
    if (k == "tabloid" || k == "tabloide") { outWidthPt = 792.0; outHeightPt = 1224.0; return true; }
    if (k == "16:9")       { outWidthPt = 960.0; outHeightPt = 540.0; return true; }
    if (k == "4:3")        { outWidthPt = 800.0; outHeightPt = 600.0; return true; }
    if (k == "square" || k == "cuadrado") { outWidthPt = 720.0; outHeightPt = 720.0; return true; }
    if (k == "indexcard" || k == "tarjeta") { outWidthPt = ConvertToPoints(5.0, GeometryUnit::Inch); outHeightPt = ConvertToPoints(3.0, GeometryUnit::Inch); return true; }
    return false;
}

void ConfigurePageGeometry(PageModel& page, const PageGeometryConfig& cfg, ContentResizePolicy policy) {
    const double oldW = (std::max)(1.0, page.EffectiveWidthPt());
    const double oldH = (std::max)(1.0, page.EffectiveHeightPt());

    double wPt = ConvertToPoints(cfg.widthValue, cfg.unit);
    double hPt = ConvertToPoints(cfg.heightValue, cfg.unit);
    if (!cfg.presetIdUtf8.empty() && ToLowerAscii(cfg.presetIdUtf8) != "custom") {
        double pw = 0.0, ph = 0.0;
        if (LookupPaperPresetPt(cfg.presetIdUtf8, pw, ph)) {
            wPt = pw;
            hPt = ph;
        }
    }
    wPt = (std::max)(72.0, wPt);
    hPt = (std::max)(72.0, hPt);

    if (cfg.landscape && hPt > wPt) std::swap(wPt, hPt);
    else if (!cfg.landscape && wPt > hPt && ToLowerAscii(cfg.presetIdUtf8) != "16:9" && ToLowerAscii(cfg.presetIdUtf8) != "4:3") {
        std::swap(wPt, hPt);
    }

    page.widthPt = wPt;
    page.heightPt = hPt;
    page.rotationDeg = 0; // orientation baked cleanly into widthPt/heightPt
    page.widthExtent = cfg.widthExtent;
    page.heightExtent = cfg.heightExtent;
    page.paperPresetIdUtf8 = cfg.presetIdUtf8.empty() ? "Custom" : cfg.presetIdUtf8;
    switch (cfg.unit) {
    case GeometryUnit::Mm:   page.extentUnitUtf8 = "mm"; break;
    case GeometryUnit::Cm:   page.extentUnitUtf8 = "cm"; break;
    case GeometryUnit::Inch: page.extentUnitUtf8 = "in"; break;
    case GeometryUnit::Px96: page.extentUnitUtf8 = "px"; break;
    default:                 page.extentUnitUtf8 = "pt"; break;
    }

    if (page.objects.empty() || policy == ContentResizePolicy::ExpandMargin) return;

    if (policy == ContentResizePolicy::ScaleProportional) {
        const double s = (std::min)(wPt / oldW, hPt / oldH);
        for (auto& o : page.objects) {
            o.bounds.x *= s; o.bounds.y *= s; o.bounds.w *= s; o.bounds.h *= s;
            o.strokeWidth *= s;
            o.fontSizePt *= s;
            o.shapeStart.x *= s; o.shapeStart.y *= s;
            o.shapeEnd.x *= s; o.shapeEnd.y *= s;
            for (auto& p : o.inkPoints) { p.x *= s; p.y *= s; }
            o.RecomputeBounds();
        }
    } else if (policy == ContentResizePolicy::ReframeCenter) {
        double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
        for (const auto& o : page.objects) {
            minX = (std::min)(minX, o.bounds.x);
            minY = (std::min)(minY, o.bounds.y);
            maxX = (std::max)(maxX, o.bounds.Right());
            maxY = (std::max)(maxY, o.bounds.Bottom());
        }
        const double contentCx = (minX + maxX) * 0.5;
        const double contentCy = (minY + maxY) * 0.5;
        const double dx = (wPt * 0.5) - contentCx;
        const double dy = (hPt * 0.5) - contentCy;
        for (auto& o : page.objects) o.Translate(dx, dy);
    }
}

std::vector<PdfExportSlice> ComputeSmartInfinitePdfCuts(
    const PageModel& page,
    double targetSliceWidthPt,
    double targetSliceHeightPt,
    double marginPt)
{
    std::vector<PdfExportSlice> slices;
    const double sw = (std::max)(144.0, targetSliceWidthPt);
    const double sh = (std::max)(144.0, targetSliceHeightPt);

    if (page.objects.empty()) {
        slices.push_back({ 0, 0, { 0.0, 0.0, sw, sh } });
        return slices;
    }

    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    for (const auto& o : page.objects) {
        minX = (std::min)(minX, o.bounds.x);
        minY = (std::min)(minY, o.bounds.y);
        maxX = (std::max)(maxX, o.bounds.Right());
        maxY = (std::max)(maxY, o.bounds.Bottom());
    }
    minX -= marginPt; minY -= marginPt;
    maxX += marginPt; maxY += marginPt;

    // Build smart cut positions along an axis: if nominal cut crosses any object's span,
    // pull the cut just before that object (unless the object itself is larger than a whole page).
    auto computeAxisCuts = [&](double axisMin, double axisMax, double step, bool horizontalAxis) {
        std::vector<double> cuts;
        cuts.push_back(axisMin);
        double cur = axisMin;
        int guard = 0;
        while (cur + step < axisMax - 1e-3 && guard++ < 2000) {
            double candidate = cur + step;
            double adjusted = candidate;
            for (const auto& o : page.objects) {
                const double oStart = horizontalAxis ? o.bounds.x : o.bounds.y;
                const double oEnd = horizontalAxis ? o.bounds.Right() : o.bounds.Bottom();
                const double oSpan = oEnd - oStart;
                if (oSpan < step * 0.85 && oStart < adjusted && oEnd > adjusted) {
                    // Shift cut just before this object with small padding so it isn't sliced in half
                    const double safeCut = oStart - 4.0;
                    if (safeCut > cur + step * 0.25) {
                        adjusted = (std::min)(adjusted, safeCut);
                    }
                }
            }
            cuts.push_back(adjusted);
            cur = adjusted;
        }
        cuts.push_back((std::max)(cur + step * 0.1, axisMax));
        return cuts;
    };

    const std::vector<double> xCuts = (page.widthExtent == PageExtentMode::Infinite)
        ? computeAxisCuts(minX, maxX, sw, true)
        : std::vector<double>{ 0.0, page.EffectiveWidthPt() };
    const std::vector<double> yCuts = (page.heightExtent == PageExtentMode::Infinite)
        ? computeAxisCuts(minY, maxY, sh, false)
        : std::vector<double>{ 0.0, page.EffectiveHeightPt() };

    for (std::size_t r = 0; r + 1 < yCuts.size(); ++r) {
        for (std::size_t c = 0; c + 1 < xCuts.size(); ++c) {
            const DocRect rect = DocRect::FromMinMax(xCuts[c], yCuts[r], xCuts[c + 1], yCuts[r + 1]);
            // Skip completely empty tiles on giant sparse infinite boards
            bool hasAny = false;
            for (const auto& o : page.objects) {
                if (o.bounds.Intersects(rect)) { hasAny = true; break; }
            }
            if (hasAny || (r == 0 && c == 0)) {
                slices.push_back({ static_cast<int>(r), static_cast<int>(c), rect });
            }
        }
    }
    return slices;
}

// ============================================================================
// B. Whiteboard Photo Transforms, Local-Space Anchored Ink & Enhancement
// ============================================================================

DocPoint ObjectLocalNormToWorld(const AnnotationObject& parent, double u, double v) noexcept {
    const double cx = parent.bounds.x + parent.bounds.w * 0.5;
    const double cy = parent.bounds.y + parent.bounds.h * 0.5;
    const double lx = (u - 0.5) * parent.bounds.w;
    const double ly = (v - 0.5) * parent.bounds.h;
    const double rad = parent.rotationDeg * (kPi / 180.0);
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    return { cx + lx * cs - ly * sn, cy + lx * sn + ly * cs };
}

DocPoint WorldToObjectLocalNorm(const AnnotationObject& parent, DocPoint worldPt) noexcept {
    const double cx = parent.bounds.x + parent.bounds.w * 0.5;
    const double cy = parent.bounds.y + parent.bounds.h * 0.5;
    const double dx = worldPt.x - cx;
    const double dy = worldPt.y - cy;
    const double rad = -parent.rotationDeg * (kPi / 180.0);
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double lx = dx * cs - dy * sn;
    const double ly = dx * sn + dy * cs;
    const double w = (std::max)(1e-6, parent.bounds.w);
    const double h = (std::max)(1e-6, parent.bounds.h);
    return { 0.5 + lx / w, 0.5 + ly / h };
}

bool AnchorStrokeToObject(AnnotationObject& childStroke, const AnnotationObject& parentObj) {
    if (parentObj.id == 0 || parentObj.bounds.Empty()) return false;
    childStroke.anchorObjectId = parentObj.id;
    childStroke.anchorInLocalCoords = true;
    const DocPoint center{ childStroke.bounds.x + childStroke.bounds.w * 0.5, childStroke.bounds.y + childStroke.bounds.h * 0.5 };
    childStroke.anchorOffset = WorldToObjectLocalNorm(parentObj, center);
    return true;
}

bool ApplyImageTransformHandle(
    DocumentModel& doc,
    ObjectTarget target,
    std::uint64_t parentId,
    TransformHandle handle,
    double dxWorld,
    double dyWorld,
    EdgeHandleMode edgeMode,
    bool proportionalDiagonal,
    bool snapRotation15Deg,
    double explicitDeltaAngleDeg)
{
    AnnotationObject* obj = FindObjMut(doc, target, parentId);
    if (!obj || obj->lockedInPlace) return false;
    const AnnotationObject oldCopy = *obj;

    constexpr double kMinDim = 16.0;
    const double oldW = (std::max)(kMinDim, obj->bounds.w);
    const double oldH = (std::max)(kMinDim, obj->bounds.h);
    const double aspect = oldW / oldH;

    // Convert world drag vector into parent's unrotated local frame for intuitive rotated edge/corner drags
    const double rad = -obj->rotationDeg * (kPi / 180.0);
    const double dlx = dxWorld * std::cos(rad) - dyWorld * std::sin(rad);
    const double dly = dxWorld * std::sin(rad) + dyWorld * std::cos(rad);

    switch (handle) {
    case TransformHandle::MoveBody:
        obj->bounds.x += dxWorld;
        obj->bounds.y += dyWorld;
        break;

    case TransformHandle::CornerTopLeft:
    case TransformHandle::CornerTopRight:
    case TransformHandle::CornerBottomLeft:
    case TransformHandle::CornerBottomRight: {
        const bool left = (handle == TransformHandle::CornerTopLeft || handle == TransformHandle::CornerBottomLeft);
        const bool top = (handle == TransformHandle::CornerTopLeft || handle == TransformHandle::CornerTopRight);
        double newW = (std::max)(kMinDim, left ? (oldW - dlx) : (oldW + dlx));
        double newH = (std::max)(kMinDim, top ? (oldH - dly) : (oldH + dly));
        if (proportionalDiagonal) {
            const double scaleW = newW / oldW;
            const double scaleH = newH / oldH;
            const double scale = (std::abs(scaleW - 1.0) >= std::abs(scaleH - 1.0)) ? scaleW : scaleH;
            newW = (std::max)(kMinDim, oldW * scale);
            newH = (std::max)(kMinDim, newW / aspect);
        }
        if (left) obj->bounds.x += (oldW - newW);
        if (top) obj->bounds.y += (oldH - newH);
        obj->bounds.w = newW;
        obj->bounds.h = newH;
        break;
    }

    case TransformHandle::EdgeLeft:
    case TransformHandle::EdgeRight:
    case TransformHandle::EdgeTop:
    case TransformHandle::EdgeBottom: {
        const double cropW = (std::max)(0.05, obj->imageCrop.right - obj->imageCrop.left);
        const double cropH = (std::max)(0.05, obj->imageCrop.bottom - obj->imageCrop.top);
        if (edgeMode == EdgeHandleMode::NonDestructiveCrop) {
            if (handle == TransformHandle::EdgeLeft) {
                const double frac = std::clamp(dlx / oldW, -obj->imageCrop.left / cropW, 0.90);
                const double newLeft = std::clamp(obj->imageCrop.left + frac * cropW, 0.0, obj->imageCrop.right - 0.05);
                const double actualFrac = (newLeft - obj->imageCrop.left) / cropW;
                obj->imageCrop.left = newLeft;
                obj->bounds.x += actualFrac * oldW;
                obj->bounds.w = (std::max)(kMinDim, oldW * (1.0 - actualFrac));
            } else if (handle == TransformHandle::EdgeRight) {
                const double frac = std::clamp(dlx / oldW, -0.90, (1.0 - obj->imageCrop.right) / cropW);
                const double newRight = std::clamp(obj->imageCrop.right + frac * cropW, obj->imageCrop.left + 0.05, 1.0);
                const double actualFrac = (newRight - obj->imageCrop.right) / cropW;
                obj->imageCrop.right = newRight;
                obj->bounds.w = (std::max)(kMinDim, oldW * (1.0 + actualFrac));
            } else if (handle == TransformHandle::EdgeTop) {
                const double frac = std::clamp(dly / oldH, -obj->imageCrop.top / cropH, 0.90);
                const double newTop = std::clamp(obj->imageCrop.top + frac * cropH, 0.0, obj->imageCrop.bottom - 0.05);
                const double actualFrac = (newTop - obj->imageCrop.top) / cropH;
                obj->imageCrop.top = newTop;
                obj->bounds.y += actualFrac * oldH;
                obj->bounds.h = (std::max)(kMinDim, oldH * (1.0 - actualFrac));
            } else {
                const double frac = std::clamp(dly / oldH, -0.90, (1.0 - obj->imageCrop.bottom) / cropH);
                const double newBot = std::clamp(obj->imageCrop.bottom + frac * cropH, obj->imageCrop.top + 0.05, 1.0);
                const double actualFrac = (newBot - obj->imageCrop.bottom) / cropH;
                obj->imageCrop.bottom = newBot;
                obj->bounds.h = (std::max)(kMinDim, oldH * (1.0 + actualFrac));
            }
            obj->imageCrop.Clamp();
        } else {
            // Independent Width / Height stretch (exact user request!)
            if (handle == TransformHandle::EdgeLeft) {
                const double newW = (std::max)(kMinDim, oldW - dlx);
                obj->bounds.x += (oldW - newW);
                obj->bounds.w = newW;
            } else if (handle == TransformHandle::EdgeRight) {
                obj->bounds.w = (std::max)(kMinDim, oldW + dlx);
            } else if (handle == TransformHandle::EdgeTop) {
                const double newH = (std::max)(kMinDim, oldH - dly);
                obj->bounds.y += (oldH - newH);
                obj->bounds.h = newH;
            } else {
                obj->bounds.h = (std::max)(kMinDim, oldH + dly);
            }
        }
        break;
    }

    case TransformHandle::RotateHandle: {
        double nextDeg = obj->rotationDeg + explicitDeltaAngleDeg;
        while (nextDeg < 0.0) nextDeg += 360.0;
        while (nextDeg >= 360.0) nextDeg -= 360.0;
        if (snapRotation15Deg) {
            const double snapped = std::round(nextDeg / 15.0) * 15.0;
            if (std::abs(nextDeg - snapped) <= 3.5) {
                nextDeg = (snapped >= 360.0) ? 0.0 : snapped;
            }
        }
        obj->rotationDeg = nextDeg;
        break;
    }
    }

    const AnnotationObject newCopy = *obj;
    SyncAnchoredChildrenFromParent(doc, target, oldCopy, newCopy);
    if (target.isCanvas) doc.RebuildCanvasIndex();
    doc.SetDirty(true);
    doc.BumpRevision();
    return true;
}

bool FlipObjectWithAnchoredInk(DocumentModel& doc, ObjectTarget target, std::uint64_t parentId, bool horizontal) {
    AnnotationObject* obj = FindObjMut(doc, target, parentId);
    if (!obj || obj->lockedInPlace) return false;
    if (obj->kind == ObjectKind::Image && !obj->pngBytes.empty()) {
        ImageProc::RgbaImage img{};
        if (ImageProc::DecodeImageBytesWic(obj->pngBytes.data(), obj->pngBytes.size(), img) && img.Valid()) {
            ImageProc::RgbaImage flipped{};
            flipped.width = img.width;
            flipped.height = img.height;
            flipped.rgba.resize(img.rgba.size());
            for (int y = 0; y < img.height; ++y) {
                for (int x = 0; x < img.width; ++x) {
                    const int sx = horizontal ? (img.width - 1 - x) : x;
                    const int sy = horizontal ? y : (img.height - 1 - y);
                    const std::size_t dst = (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(x)) * 4u;
                    const std::size_t src = (static_cast<std::size_t>(sy) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(sx)) * 4u;
                    std::memcpy(&flipped.rgba[dst], &img.rgba[src], 4u);
                }
            }
            std::vector<std::uint8_t> reEncoded;
            if (ImageProc::EncodeRgbaToPngWic(flipped, reEncoded) && !reEncoded.empty()) {
                obj->pngBytes = std::move(reEncoded);
            }
        }
    }
    const AnnotationObject parentSnap = *obj;

    auto flipChild = [&](AnnotationObject& ch) {
        if (ch.anchorObjectId != parentSnap.id) return;
        for (auto& pt : ch.inkPoints) {
            DocPoint uv = WorldToObjectLocalNorm(parentSnap, { pt.x, pt.y });
            if (horizontal) uv.x = 1.0 - uv.x;
            else uv.y = 1.0 - uv.y;
            const DocPoint nw = ObjectLocalNormToWorld(parentSnap, uv.x, uv.y);
            pt.x = nw.x; pt.y = nw.y;
        }
        ch.RecomputeBounds();
    };

    if (target.isCanvas) {
        std::vector<std::uint64_t> cids;
        for (const auto& o : doc.CanvasObjects()) if (o.anchorObjectId == parentSnap.id) cids.push_back(o.id);
        for (auto id : cids) if (auto* c = doc.FindCanvasObjectMutable(id)) flipChild(*c);
        doc.RebuildCanvasIndex();
    } else if (auto* objs = GetMutableObjects(doc, target)) {
        for (auto& o : *objs) flipChild(o);
    }
    doc.SetDirty(true);
    doc.BumpRevision();
    return true;
}

bool SetObjectLockedAsBackground(DocumentModel& doc, ObjectTarget target, std::uint64_t objectId, bool locked) {
    AnnotationObject* obj = FindObjMut(doc, target, objectId);
    if (!obj) return false;
    obj->lockedInPlace = locked;
    if (locked) obj->zOrder = 0; // Push to background layer order
    doc.SetDirty(true);
    doc.BumpRevision();
    return true;
}

bool RectifyWhiteboardPerspectiveBgra32(
    const RasterImageBgra32& src,
    const DocPoint srcCornersPx[4],
    int outWidthPx,
    int outHeightPx,
    RasterImageBgra32& outRectified)
{
    if (!src.Valid() || !srcCornersPx || outWidthPx < 8 || outHeightPx < 8 || outWidthPx > 8192 || outHeightPx > 8192) {
        return false;
    }

    // Solve homography mapping destination rectangle corners -> source quad corners (inverse mapping for artifact-free sampling)
    const double dstX[4] = { 0.0, static_cast<double>(outWidthPx - 1), static_cast<double>(outWidthPx - 1), 0.0 };
    const double dstY[4] = { 0.0, 0.0, static_cast<double>(outHeightPx - 1), static_cast<double>(outHeightPx - 1) };

    double A[8][8]{};
    double b[8]{};
    for (int i = 0; i < 4; ++i) {
        const double x = dstX[i], y = dstY[i];
        const double u = srcCornersPx[i].x, v = srcCornersPx[i].y;
        const int r0 = i * 2;
        const int r1 = r0 + 1;
        A[r0][0] = x; A[r0][1] = y; A[r0][2] = 1.0; A[r0][6] = -u * x; A[r0][7] = -u * y; b[r0] = u;
        A[r1][3] = x; A[r1][4] = y; A[r1][5] = 1.0; A[r1][6] = -v * x; A[r1][7] = -v * y; b[r1] = v;
    }

    double h[8]{};
    if (!SolveLinear8x8(A, b, h)) return false;

    outRectified.width = outWidthPx;
    outRectified.height = outHeightPx;
    outRectified.pixels.resize(static_cast<std::size_t>(outWidthPx) * static_cast<std::size_t>(outHeightPx) * 4u);

    const int sw = src.width;
    const int sh = src.height;

    for (int y = 0; y < outHeightPx; ++y) {
        std::uint8_t* dstRow = outRectified.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(outWidthPx) * 4u;
        for (int x = 0; x < outWidthPx; ++x) {
            const double w = h[6] * x + h[7] * y + 1.0;
            const double invW = (std::abs(w) > 1e-9) ? (1.0 / w) : 1.0;
            const double sx = std::clamp((h[0] * x + h[1] * y + h[2]) * invW, 0.0, static_cast<double>(sw - 1));
            const double sy = std::clamp((h[3] * x + h[4] * y + h[5]) * invW, 0.0, static_cast<double>(sh - 1));

            const int x0 = static_cast<int>(sx);
            const int y0 = static_cast<int>(sy);
            const int x1 = (std::min)(x0 + 1, sw - 1);
            const int y1 = (std::min)(y0 + 1, sh - 1);
            const double fx = sx - x0;
            const double fy = sy - y0;

            const std::uint8_t* p00 = src.pixels.data() + (static_cast<std::size_t>(y0) * sw + x0) * 4u;
            const std::uint8_t* p10 = src.pixels.data() + (static_cast<std::size_t>(y0) * sw + x1) * 4u;
            const std::uint8_t* p01 = src.pixels.data() + (static_cast<std::size_t>(y1) * sw + x0) * 4u;
            const std::uint8_t* p11 = src.pixels.data() + (static_cast<std::size_t>(y1) * sw + x1) * 4u;

            for (int c = 0; c < 4; ++c) {
                const double top = p00[c] * (1.0 - fx) + p10[c] * fx;
                const double bot = p01[c] * (1.0 - fx) + p11[c] * fx;
                dstRow[x * 4 + c] = static_cast<std::uint8_t>(std::clamp(std::lround(top * (1.0 - fy) + bot * fy), 0l, 255l));
            }
        }
    }
    return true;
}

bool EnhanceWhiteboardBgra32(
    const RasterImageBgra32& src,
    WhiteboardFilterMode mode,
    double strength,
    RasterImageBgra32& outEnhanced)
{
    if (!src.Valid()) return false;
    outEnhanced = src;
    const double st = std::clamp(strength, 0.0, 1.0);
    if (mode == WhiteboardFilterMode::None || st < 0.01) return true;

    const int w = src.width;
    const int h = src.height;
    // Downsampled local illumination grid (32x32) removes ceiling shadow gradients in O(N) time
    const int gw = (std::min)(32, (std::max)(2, w / 16));
    const int gh = (std::min)(32, (std::max)(2, h / 16));
    std::vector<std::array<double, 3>> bgGrid(static_cast<std::size_t>(gw * gh), { 240.0, 240.0, 240.0 });

    for (int gy = 0; gy < gh; ++gy) {
        const int y0 = (gy * h) / gh;
        const int y1 = ((gy + 1) * h) / gh;
        for (int gx = 0; gx < gw; ++gx) {
            const int x0 = (gx * w) / gw;
            const int x1 = ((gx + 1) * w) / gw;
            std::vector<std::uint8_t> rVals, gVals, bVals;
            const int stepX = (std::max)(1, (x1 - x0) / 8);
            const int stepY = (std::max)(1, (y1 - y0) / 8);
            for (int y = y0; y < y1; y += stepY) {
                for (int x = x0; x < x1; x += stepX) {
                    const std::uint8_t* p = src.pixels.data() + (static_cast<std::size_t>(y) * w + x) * 4u;
                    bVals.push_back(p[0]); gVals.push_back(p[1]); rVals.push_back(p[2]);
                }
            }
            if (!rVals.empty()) {
                std::sort(bVals.begin(), bVals.end());
                std::sort(gVals.begin(), gVals.end());
                std::sort(rVals.begin(), rVals.end());
                // 85th percentile estimates bright board surface for Whiteboard; 25th for dark boards
                const std::size_t qIdx = (mode == WhiteboardFilterMode::WhiteboardClean)
                    ? (rVals.size() * 85u / 100u)
                    : (rVals.size() * 25u / 100u);
                const std::size_t ci = (std::min)(qIdx, rVals.size() - 1u);
                bgGrid[static_cast<std::size_t>(gy * gw + gx)] = {
                    static_cast<double>(bVals[ci]),
                    static_cast<double>(gVals[ci]),
                    static_cast<double>(rVals[ci])
                };
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        const double fy = (static_cast<double>(y) + 0.5) * gh / h - 0.5;
        const int gy0 = std::clamp(static_cast<int>(std::floor(fy)), 0, gh - 1);
        const int gy1 = (std::min)(gy0 + 1, gh - 1);
        const double ty = std::clamp(fy - gy0, 0.0, 1.0);

        for (int x = 0; x < w; ++x) {
            const double fx = (static_cast<double>(x) + 0.5) * gw / w - 0.5;
            const int gx0 = std::clamp(static_cast<int>(std::floor(fx)), 0, gw - 1);
            const int gx1 = (std::min)(gx0 + 1, gw - 1);
            const double tx = std::clamp(fx - gx0, 0.0, 1.0);

            std::uint8_t* p = outEnhanced.pixels.data() + (static_cast<std::size_t>(y) * w + x) * 4u;
            const auto& g00 = bgGrid[static_cast<std::size_t>(gy0 * gw + gx0)];
            const auto& g10 = bgGrid[static_cast<std::size_t>(gy0 * gw + gx1)];
            const auto& g01 = bgGrid[static_cast<std::size_t>(gy1 * gw + gx0)];
            const auto& g11 = bgGrid[static_cast<std::size_t>(gy1 * gw + gx1)];

            for (int c = 0; c < 3; ++c) {
                const double bg = (g00[c] * (1.0 - tx) + g10[c] * tx) * (1.0 - ty) +
                                  (g01[c] * (1.0 - tx) + g11[c] * tx) * ty;
                const double orig = static_cast<double>(p[c]);
                double norm = orig;
                if (mode == WhiteboardFilterMode::WhiteboardClean) {
                    const double ratio = orig / (std::max)(24.0, bg);
                    // Stretch near-white background cleanly to 255 while keeping dark/colored marker strokes crisp
                    norm = (ratio > 0.88) ? 255.0 : std::clamp((ratio / 0.88) * 238.0, 0.0, 255.0);
                } else if (mode == WhiteboardFilterMode::GreenboardClean) {
                    const double diff = orig - bg;
                    const double targetBg = (c == 1) ? 58.0 : 32.0;
                    norm = std::clamp(targetBg + diff * 1.45, 0.0, 255.0);
                } else {
                    const double diff = orig - bg;
                    norm = std::clamp(24.0 + diff * 1.55, 0.0, 255.0);
                }
                const double blended = orig * (1.0 - st) + norm * st;
                p[c] = static_cast<std::uint8_t>(std::clamp(std::lround(blended), 0l, 255l));
            }
        }
    }
    return true;
}

// ============================================================================
// C. Multi-Object Lasso Batch Transform (3.1)
// ============================================================================

bool TransformSelectionBatch(
    DocumentModel& doc,
    ObjectTarget target,
    const std::vector<std::uint64_t>& objectIds,
    double scaleX,
    double scaleY,
    double rotateDeg,
    const DocColor* optionalNewColor)
{
    if (objectIds.empty()) return false;
    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    std::vector<AnnotationObject*> ptrs;
    for (std::uint64_t id : objectIds) {
        if (auto* o = FindObjMut(doc, target, id)) {
            if (o->lockedInPlace) continue;
            ptrs.push_back(o);
            minX = (std::min)(minX, o->bounds.x);
            minY = (std::min)(minY, o->bounds.y);
            maxX = (std::max)(maxX, o->bounds.Right());
            maxY = (std::max)(maxY, o->bounds.Bottom());
        }
    }
    if (ptrs.empty()) return false;

    const double cx = (minX + maxX) * 0.5;
    const double cy = (minY + maxY) * 0.5;
    const double rad = rotateDeg * (kPi / 180.0);
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double sx = std::clamp(scaleX, 0.05, 20.0);
    const double sy = std::clamp(scaleY, 0.05, 20.0);

    auto mapPt = [&](double px, double py) -> DocPoint {
        const double lx = (px - cx) * sx;
        const double ly = (py - cy) * sy;
        return { cx + lx * cs - ly * sn, cy + lx * sn + ly * cs };
    };

    for (auto* o : ptrs) {
        if (optionalNewColor) o->strokeColor = *optionalNewColor;
        if (o->kind == ObjectKind::InkStroke) {
            for (auto& p : o->inkPoints) {
                const DocPoint np = mapPt(p.x, p.y);
                p.x = np.x; p.y = np.y;
            }
            o->RecomputeBounds();
        } else {
            const DocPoint oc = mapPt(o->bounds.x + o->bounds.w * 0.5, o->bounds.y + o->bounds.h * 0.5);
            o->bounds.w *= sx;
            o->bounds.h *= sy;
            o->bounds.x = oc.x - o->bounds.w * 0.5;
            o->bounds.y = oc.y - o->bounds.h * 0.5;
            o->rotationDeg += rotateDeg;
            if (o->kind == ObjectKind::Shape) {
                o->shapeStart = mapPt(o->shapeStart.x, o->shapeStart.y);
                o->shapeEnd = mapPt(o->shapeEnd.x, o->shapeEnd.y);
            }
        }
    }
    if (target.isCanvas) doc.RebuildCanvasIndex();
    doc.SetDirty(true);
    doc.BumpRevision();
    return true;
}

// ============================================================================
// D. Local Wi-Fi Quick Inbox Server (iPhone -> Windows instant whiteboard push)
// ============================================================================

bool WhiteboardQuickInboxServer::Start(
    std::uint16_t preferredPort,
    std::string& outToken,
    std::uint16_t& outBoundPort,
    std::string* outErr)
{
    Stop();
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (outErr) *outErr = "WSAStartup fallo.";
        return false;
    }

    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        if (outErr) *outErr = "socket() fallo.";
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(preferredPort);
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        addr.sin_port = 0; // Let OS assign ephemeral free port
        if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            ::closesocket(s);
            if (outErr) *outErr = "bind() fallo para buzon local de pizarra.";
            return false;
        }
    }
    int addrLen = sizeof(addr);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addrLen) == SOCKET_ERROR || ::listen(s, 4) == SOCKET_ERROR) {
        ::closesocket(s);
        if (outErr) *outErr = "listen() fallo para buzon local de pizarra.";
        return false;
    }

    std::random_device rd;
    std::mt19937_64 gen(rd());
    char tokBuf[33]{};
    std::snprintf(tokBuf, sizeof(tokBuf), "%016llx%016llx",
        static_cast<unsigned long long>(gen()), static_cast<unsigned long long>(gen()));
    token_ = tokBuf;
    port_ = ntohs(addr.sin_port);
    listenSocket_ = static_cast<std::uintptr_t>(s);
    stopReq_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    worker_ = std::thread(&WhiteboardQuickInboxServer::ServeLoop, this);

    outToken = token_;
    outBoundPort = port_;
    return true;
#else
    (void)preferredPort; (void)outToken; (void)outBoundPort;
    if (outErr) *outErr = "QuickInboxServer solo disponible en Windows.";
    return false;
#endif
}

void WhiteboardQuickInboxServer::Stop() {
    stopReq_.store(true, std::memory_order_release);
#ifdef _WIN32
    if (listenSocket_ != ~static_cast<std::uintptr_t>(0)) {
        ::closesocket(static_cast<SOCKET>(listenSocket_));
        listenSocket_ = ~static_cast<std::uintptr_t>(0);
    }
#endif
    if (worker_.joinable()) worker_.join();
    running_.store(false, std::memory_order_release);
}

std::string WhiteboardQuickInboxServer::PairingUrlUtf8() const {
    return "http://127.0.0.1:" + std::to_string(port_) + "/upload?token=" + token_;
}

std::vector<QuickInboxPhoto> WhiteboardQuickInboxServer::DrainReceivedPhotos() {
    std::lock_guard<std::mutex> lk(inboxMtx_);
    std::vector<QuickInboxPhoto> out;
    out.swap(inbox_);
    return out;
}

void WhiteboardQuickInboxServer::ServeLoop() {
#ifdef _WIN32
    while (!stopReq_.load(std::memory_order_acquire)) {
        SOCKET srv = static_cast<SOCKET>(listenSocket_);
        if (srv == INVALID_SOCKET) break;

        fd_set rfds{};
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        timeval tv{ 0, 100000 }; // 100 ms poll timeout so Stop() returns promptly
        const int ready = ::select(0, &rfds, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        SOCKET cli = ::accept(srv, nullptr, nullptr);
        if (cli == INVALID_SOCKET) continue;

        DWORD rcvTimeout = 2000;
        setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTimeout), sizeof(rcvTimeout));

        std::string raw;
        char buf[4096];
        int got = 0;
        std::size_t expectedTotal = 0;
        std::size_t headerEnd = std::string::npos;
        while ((got = ::recv(cli, buf, sizeof(buf), 0)) > 0) {
            raw.append(buf, static_cast<std::size_t>(got));
            if (headerEnd == std::string::npos) {
                headerEnd = raw.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    const std::string hdrLow = ToLowerAscii(raw.substr(0, headerEnd));
                    const auto clPos = hdrLow.find("content-length:");
                    if (clPos != std::string::npos) {
                        const std::size_t cl = static_cast<std::size_t>(std::strtoull(hdrLow.c_str() + clPos + 15, nullptr, 10));
                        expectedTotal = headerEnd + 4u + (std::min<std::size_t>)(cl, 24u * 1024u * 1024u);
                    }
                }
            }
            if (expectedTotal > 0 && raw.size() >= expectedTotal) break;
            if (raw.size() > 25u * 1024u * 1024u) break;
        }

        const char* resp = "HTTP/1.1 401 Unauthorized\r\nContent-Length: 12\r\nConnection: close\r\n\r\nUnauthorized";
        if (headerEnd != std::string::npos) {
            const std::string reqLine = raw.substr(0, raw.find("\r\n"));
            const bool tokenOk = (reqLine.find("token=" + token_) != std::string::npos) ||
                                 (raw.substr(0, headerEnd).find("X-CuadernU-Token: " + token_) != std::string::npos);
            if (tokenOk && reqLine.rfind("POST /upload", 0) == 0) {
                const std::size_t bodyStart = headerEnd + 4u;
                std::vector<std::uint8_t> body(raw.begin() + static_cast<std::ptrdiff_t>(bodyStart), raw.end());
                if (!body.empty()) {
                    QuickInboxPhoto photo{};
                    photo.filenameUtf8 = "pizarra_iphone.jpg";
                    photo.mimeTypeUtf8 = "image/jpeg";
                    photo.sha256Hex = CudocV2Storage::ComputeSha256Hex(body.data(), body.size());
                    photo.bytes = std::move(body);
                    {
                        std::lock_guard<std::mutex> lk(inboxMtx_);
                        inbox_.push_back(std::move(photo));
                    }
                    resp = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
                } else {
                    resp = "HTTP/1.1 400 Bad Request\r\nContent-Length: 5\r\nConnection: close\r\n\r\nEmpty";
                }
            }
        }
        ::send(cli, resp, static_cast<int>(std::strlen(resp)), 0);
        ::closesocket(cli);
    }
#endif
}

} // namespace DocStudio::WhiteboardGeometry
