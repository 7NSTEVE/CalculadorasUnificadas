#pragma once

#include "command_stack.hpp"
#include "doc_types.hpp"
#include "document_model.hpp"
#include "../pdf/winrt_adapters.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace DocStudio::WhiteboardGeometry {

// ============================================================================
// A. Page & Infinite Board Geometry Engine (3.2-bis A)
// ============================================================================

enum class GeometryUnit : std::uint8_t {
    Pt = 0,
    Mm = 1,
    Cm = 2,
    Inch = 3,
    Px96 = 4
};

enum class ContentResizePolicy : std::uint8_t {
    ExpandMargin = 0,      // Keep existing objects at exact coordinates without distorting
    ScaleProportional = 1, // Scale objects proportionally to fit new bounds
    ReframeCenter = 2      // Re-center existing content bounding box inside new page
};

enum class ReadingDirection : std::uint8_t {
    VerticalContinuous = 0,
    HorizontalPaged = 1,
    DoublePageSpread = 2
};

struct PageGeometryConfig {
    std::string presetIdUtf8 = "A4"; // A3, A4, A5, B5, Letter, Legal, Tabloid, 16:9, 4:3, Square, IndexCard, Custom
    double widthValue = 595.276;
    double heightValue = 841.890;
    GeometryUnit unit = GeometryUnit::Pt;
    bool landscape = false;
    PageExtentMode widthExtent = PageExtentMode::Fixed;
    PageExtentMode heightExtent = PageExtentMode::Fixed;
};

struct PdfExportSlice {
    int sliceRow = 0;
    int sliceCol = 0;
    DocRect worldRect{};
};

double ConvertToPoints(double value, GeometryUnit unit) noexcept;
double ConvertFromPoints(double pt, GeometryUnit unit) noexcept;
GeometryUnit ParseGeometryUnit(const std::string& unitUtf8) noexcept;

// Resolves standard presets ("A3", "A4", "A5", "B5", "Letter", "Legal", "Tabloid", "16:9", "4:3",
// "Square", "IndexCard") into exact (widthPt, heightPt). Returns false if preset is unknown/Custom.
bool LookupPaperPresetPt(const std::string& presetIdUtf8, double& outWidthPt, double& outHeightPt) noexcept;

// Applies custom size, unit, orientation, and independent Fixed/Infinite axes to a PageModel,
// handling existing content according to `policy`.
void ConfigurePageGeometry(
    PageModel& page,
    const PageGeometryConfig& cfg,
    ContentResizePolicy policy = ContentResizePolicy::ExpandMargin);

// Smart infinite-canvas pagination: divides an infinite page/board into printable PDF slices
// while shifting cut lines to avoid slicing formulas, images, or ink strokes in half.
std::vector<PdfExportSlice> ComputeSmartInfinitePdfCuts(
    const PageModel& page,
    double targetSliceWidthPt = 595.276,
    double targetSliceHeightPt = 841.890,
    double marginPt = 24.0);

// ============================================================================
// B. Whiteboard Photo Direct Manipulation, Anchored Ink & Local Enhancement (3.2-bis B)
// ============================================================================

enum class TransformHandle : std::uint8_t {
    MoveBody = 0,
    CornerTopLeft = 1,
    CornerTopRight = 2,
    CornerBottomLeft = 3,
    CornerBottomRight = 4,
    EdgeLeft = 5,
    EdgeRight = 6,
    EdgeTop = 7,
    EdgeBottom = 8,
    RotateHandle = 9
};

enum class EdgeHandleMode : std::uint8_t {
    ResizeIndependentAxis = 0, // Stretch/compress width or height independently
    NonDestructiveCrop = 1     // Crop excess wall/desks without destroying original full-res pixels
};

enum class WhiteboardFilterMode : std::uint8_t {
    None = 0,
    WhiteboardClean = 1, // White dry-erase board: remove shadows/glare, boost markers, clean paper white
    GreenboardClean = 2, // Green chalkboard: normalize chalk contrast
    BlackboardClean = 3  // Dark slate chalkboard: boost bright chalk, deepen slate
};

// Transforms a point from parent object's normalized local coordinates [0..1]x[0..1]
// (accounting for bounds + rotation around center) to page/world coordinates, and inverse.
DocPoint ObjectLocalNormToWorld(const AnnotationObject& parent, double u, double v) noexcept;
DocPoint WorldToObjectLocalNorm(const AnnotationObject& parent, DocPoint worldPt) noexcept;

// Anchors an ink stroke (or annotation) onto a parent photo/object in local normalized coordinates.
// Returns true if anchored; subsequent move/scale/stretch/crop/rotate of parent keeps ink 100% aligned!
bool AnchorStrokeToObject(AnnotationObject& childStroke, const AnnotationObject& parentObj);

// Applies an interactive handle drag to `parentObj` (move, diagonal proportional/free resize,
// independent width/height resize, non-destructive crop, or snapped/free rotation) AND updates
// all anchored children on `pageOrCanvas` with 100% geometric fidelity.
bool ApplyImageTransformHandle(
    DocumentModel& doc,
    ObjectTarget target,
    std::uint64_t parentId,
    TransformHandle handle,
    double dxWorld,
    double dyWorld,
    EdgeHandleMode edgeMode = EdgeHandleMode::ResizeIndependentAxis,
    bool proportionalDiagonal = true,
    bool snapRotation15Deg = true,
    double explicitDeltaAngleDeg = 0.0);

// Flips object horizontally or vertically (mirroring anchored ink strokes consistently)
bool FlipObjectWithAnchoredInk(
    DocumentModel& doc,
    ObjectTarget target,
    std::uint64_t parentId,
    bool horizontal);

// Locks/unlocks photo as immovable background ("Fijar foto como fondo")
bool SetObjectLockedAsBackground(
    DocumentModel& doc,
    ObjectTarget target,
    std::uint64_t objectId,
    bool locked);

// 4-point perspective homography rectification (DLT 8x8 solver + bilinear resampling)
// for angled classroom whiteboard photos taken from the back row.
// `srcCornersPx` order: [0]=TopLeft, [1]=TopRight, [2]=BottomRight, [3]=BottomLeft in source pixels.
bool RectifyWhiteboardPerspectiveBgra32(
    const RasterImageBgra32& src,
    const DocPoint srcCornersPx[4],
    int outWidthPx,
    int outHeightPx,
    RasterImageBgra32& outRectified);

// 100% local illumination-normalizing whiteboard filter (Whiteboard / Greenboard / Blackboard)
bool EnhanceWhiteboardBgra32(
    const RasterImageBgra32& src,
    WhiteboardFilterMode mode,
    double strength, // 0.0 .. 1.0
    RasterImageBgra32& outEnhanced);

// ============================================================================
// C. Ink 3.1 Multi-Object Lasso Transform & Handwriting Restyle
// ============================================================================

// Scales, rotates around group centroid, and/or recolors multiple selected objects atomically
bool TransformSelectionBatch(
    DocumentModel& doc,
    ObjectTarget target,
    const std::vector<std::uint64_t>& objectIds,
    double scaleX,
    double scaleY,
    double rotateDeg,
    const DocColor* optionalNewColor = nullptr);

// ============================================================================
// D. Local Wi-Fi Quick Inbox Receiver (iPhone -> Windows < 2 s photo transfer)
// ============================================================================

struct QuickInboxPhoto {
    std::string filenameUtf8;
    std::string mimeTypeUtf8;
    std::string sha256Hex;
    std::vector<std::uint8_t> bytes;
};

class WhiteboardQuickInboxServer {
public:
    WhiteboardQuickInboxServer() = default;
    ~WhiteboardQuickInboxServer() { Stop(); }

    bool Start(
        std::uint16_t preferredPort,
        std::string& outToken,
        std::uint16_t& outBoundPort,
        std::string* outErr = nullptr,
        bool bindLanAllInterfaces = false);
    void Stop();

    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    bool IsLanBound() const noexcept { return lanBound_; }
    std::uint16_t Port() const noexcept { return port_; }
    const std::string& Token() const noexcept { return token_; }
    std::string PairingUrlUtf8() const;
    std::string PairingQrPayloadUtf8() const;
    static std::string DetectBestLanIpv4Utf8();

    std::vector<QuickInboxPhoto> DrainReceivedPhotos();

private:
    std::atomic<bool> running_{ false };
    std::atomic<bool> stopReq_{ false };
    bool lanBound_ = false;
    std::uint16_t port_ = 0;
    std::string token_;
    std::uintptr_t listenSocket_ = ~static_cast<std::uintptr_t>(0);
    std::thread worker_;
    std::mutex inboxMtx_;
    std::vector<QuickInboxPhoto> inbox_;

    void ServeLoop();
};

// ============================================================================
// E. Quick Photo Tray & Camera Shortcut (7-10 Recent Photos -> 1-Click Insert)
// ============================================================================

struct QuickPhotoCandidate {
    std::filesystem::path fullPath;
    std::string filenameUtf8;
    std::string sourceLabelUtf8; // "Wi-Fi movil", "Camara", "Capturas", "Imagenes", "Descargas"
    std::int64_t modifiedEpochSec = 0;
    std::size_t fileSizeBytes = 0;
    bool fromWifiInbox = false;
    std::vector<std::uint8_t> rawBytes;
    RasterImageBgra32 thumbnailBgra;
};

// Scans Wi-Fi inbox + Camera Roll / Screenshots / Pictures / Downloads (or explicit `extraDirs`)
// and returns up to `maxCount` (default 10, clamped 1..10) newest photos with WIC-decoded thumbnails.
std::vector<QuickPhotoCandidate> ScanRecentPhotosForQuickTray(
    std::size_t maxCount = 10,
    const std::vector<QuickInboxPhoto>* inboxPhotos = nullptr,
    const std::vector<std::filesystem::path>* extraDirs = nullptr,
    int thumbMaxPx = 160);

// Inserts a selected quick photo onto the active notebook page or infinite whiteboard (undoable via CommandStack).
// Optionally applies EnhanceWhiteboardBgra32(..., WhiteboardClean) on insertion.
std::uint64_t InsertQuickPhotoToDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    const QuickPhotoCandidate& candidate,
    bool applyWhiteboardClean = false,
    DocPoint placePos = { 64.0, 72.0 });

} // namespace DocStudio::WhiteboardGeometry
