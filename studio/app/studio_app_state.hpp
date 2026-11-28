#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <objidl.h>
#include <gdiplus.h>
#include <roapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <psapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "../../ui_glass/translucent_tokens.hpp"
#include "../../ui_glass/translucent_math.hpp"
#include "../../ui_glass/vector_icons.hpp"
#include "../../ui_glass/gdi_translucent.hpp"
#include "../../ui_glass/hig_dialog_theme.hpp"

#include "../app_core/agent_parity_bridge.hpp"
#include "../engine/compositor/vitral_compositor.hpp"
#include "../engine/ui/vitral_ui_kit.hpp"
#include "../engine/ui/vitral_uia_provider.hpp"

#include "canvas_manipulation.hpp"
#include "projector_window.hpp"
#include "stem_gui_dialogs.hpp"
#include "studio_actions.hpp"
#include "studio_cli_dispatch.hpp"
#include "studio_closure_dialogs.hpp"
#include "studio_command_ids.hpp"
#include "studio_feature_dialogs.hpp"
#include "studio_funciones_experimentales.hpp"
#include "studio_casio_real_panel.hpp"
#include "studio_tutor_panel.hpp"

#include "../core/accessibility_engine.hpp"
#include "../core/airdrop_windows_receiver.hpp"
#include "../core/ai_canvas_agent.hpp"
#include "../core/ai_provider_vault.hpp"
#include "../core/audio_timeline.hpp"
#include "../core/camera.hpp"
#include "../core/collaboration_publish_sync.hpp"
#include "../core/command_stack.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"
#include "../core/image_processing.hpp"
#include "../core/inline_url_parser.hpp"
#include "../core/knowledge_graph.hpp"
#include "../core/lan_remote.hpp"
#include "../core/notebook_vault.hpp"
#include "../core/smart_script_reflow.hpp"
#include "../core/structured_database.hpp"
#include "../core/studio_profile_store.hpp"
#include "../core/study_assistant_tools.hpp"
#include "../core/utf_conv.hpp"
#include "../interop/notebook_migration_engine.hpp"
#include "../interop/notion_markdown.hpp"
#include "../interop/universal_formats_clipper.hpp"
#include "../math/reactive_math_chemistry.hpp"
#include "../media/native_video_engine.hpp"
#include "../media/webview2_html_host.hpp"
#include "../mcp/mcp_gui_ipc.hpp"
#include "../mcp/mcp_server.hpp"
#include "../pdf/flexcil_study_overlay.hpp"
#include "../pdf/interop_openxml.hpp"
#include "../pdf/pdf_parser.hpp"
#include "../pdf/pdf_signer.hpp"
#include "../pdf/pdf_writer.hpp"
#include "../pdf/table_interop.hpp"
#include "../pdf/winrt_adapters.hpp"
#include "../render/d2d_renderer.hpp"

#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
#include "studio_gemini_notebook_dialog.hpp"
#endif
#ifdef DOC_STUDIO_HAS_ACADEMIC
#include "studio_matricula_tec_dialog.hpp"
#include "studio_tec_digital_dialog.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace DocStudio::App {

using namespace DocStudio;
using namespace DocStudio::CmdIds;

inline constexpr const wchar_t* kMainClassName      = L"CalculadoraUnificadaDocStudioWnd";
inline constexpr const wchar_t* kViewportClassName  = L"CalculadoraUnificadaDocStudioViewport";
inline constexpr const wchar_t* kSidebarClassName   = L"CalculadoraUnificadaDocStudioSidebar";
inline constexpr const wchar_t* kInspectorClassName = L"CalculadoraUnificadaDocStudioInspector";
inline constexpr const wchar_t* kCalcPanelClassName = L"CalculadoraUnificadaDocStudioCalcPanel";
inline constexpr const wchar_t* kQuickPhotoClassName = L"CalculadoraUnificadaDocStudioQuickPhoto";
inline constexpr const wchar_t* kPromptClassName    = L"CalculadoraUnificadaDocStudioPrompt";

inline constexpr int kTopChromeH    = 54;
inline constexpr int kBottomStatusH = 30;
inline constexpr int kSidebarWidth  = 228;
inline constexpr int kInspectorWidth = 296;
inline constexpr int kCalcPanelWidth = 310;
inline constexpr int kCalcEdgeTabWidth = 22;

inline constexpr UINT WM_APP_ASYNC_PAGE_READY    = WM_APP + 101;
inline constexpr UINT WM_APP_TAKE_SCREENSHOT     = WM_APP + 102;
inline constexpr UINT WM_APP_CASIO_INBOX_READY   = WM_APP + 103;
inline constexpr UINT WM_APP_HTML_SNAPSHOT_READY = WM_APP + 104;
inline constexpr UINT WM_APP_DRAFT_RECOVERY      = WM_APP + 105;
inline constexpr UINT WM_APP_MCP_DISPATCH        = Mcp::kWmAppMcpDispatch;
inline constexpr UINT WM_APP_ASYNC_JOB_DONE      = WM_APP + 107;

struct HtmlSnapshotPayload {
    std::uint64_t objectId = 0;
    bool isCanvas = false;
    std::size_t pageIndex = 0;
    std::vector<std::uint8_t> pngBytes;
};

struct AsyncJobUiCallbackPayload {
    std::function<void()> applyOnUiThread;
};

// Dynamic on-demand timer IDs (0 active timers when idle => 0.0% CPU / 0.0% GPU!)
inline constexpr UINT_PTR kTimerIdReplay        = 701;
inline constexpr UINT_PTR kTimerIdGif           = 703;
inline constexpr UINT_PTR kTimerIdPomodoro      = 704;
inline constexpr UINT_PTR kTimerIdVideo         = 705;
inline constexpr UINT_PTR kTimerIdAutoSync      = 706;
inline constexpr UINT_PTR kTimerIdDraftAutosave = 707;

inline constexpr UINT kDraftAutosaveMs = 60u * 1000u;
inline constexpr int  kDraftKeepDays   = 30;

inline int DpiSc(int px96, UINT dpi) noexcept {
    return MulDiv(px96, static_cast<int>((dpi >= 72u && dpi <= 480u) ? dpi : 96u), 96);
}

enum class ToolKind {
    Hand = 0,
    Pen,
    Highlighter,
    Eraser,
    Lasso,
    Laser,
    ShapeRect,
    ShapeArrow,
    TextBox,
    Crop
};

enum class ToolbarZone {
    Leading = 0,
    CenterTools,
    CenterInk,
    CenterHub,
    TrailingUtility,
    TrailingProminent,
    StatusZoom
};

struct ToolbarBtn {
    WORD id = 0;
    const wchar_t* label = nullptr;
    std::wstring labelOwned;
    int width = 32;
    ToolbarZone zone = ToolbarZone::CenterTools;
    UiGlass::IconId icon = UiGlass::IconId::Document;
    bool hasIcon = true;
    bool hasLabel = false;
    bool accent = false;
    bool isSwatch = false;
    COLORREF swatchColor = 0;
    bool visible = true;
};

struct GlassCapsuleGroup {
    RECT rc{};
    bool prominent = false;
    bool visible = false;
};

struct InspectorHitBtn {
    RECT rc{};
    WORD cmdId = 0;
    int tabIdx = -1;
    std::string parityCmdId;
};

struct CalcKeyHit {
    RECT rc{};
    std::string token;
    WORD cmdId = 0;
};

struct StudioAppState {
    // Nucleo sin ventana + 3 registros unicos de Fase 1 (Paridad Persona-Agente)
    CuadernU::Core::PuenteParidadAgente parity;
    // Arbol declarativo Vitral UI Kit + proveedor Windows UIA (Fase 5)
    std::unique_ptr<Vitral::Ui::VitralShell> vitralShell;
    // Compositor GPU 4-capas DirectComposition de Vitral (tinta humeda < 1 ms cuando GPU HW esta activo)
    Vitral::VitralCompositor vitralCompositor;
    bool vitralWetInkEnabled = false;

    HWND hwndMain = nullptr;
    HWND hwndViewport = nullptr;
    HWND hwndSidebar = nullptr;
    HWND hwndInspector = nullptr;
    HWND hwndCalcPanel = nullptr;
    HWND hwndSearchEdit = nullptr;
    RECT calcEdgeTabRc{};
    RECT calcFaceplateRect{};
    std::vector<CalcKeyHit> calcPanelHits;
    std::unique_ptr<RealCasioPanelHost> realCasioHost;
    bool cliShowCalcPanel = false;
    DocStudio::AirDropWin::AirDropWindowsServer airDropServer;
    DocStudio::WhiteboardGeometry::WhiteboardQuickInboxServer whiteboardInbox;
    std::vector<DocStudio::WhiteboardGeometry::QuickInboxPhoto> cachedWifiPhotos;
    std::unique_ptr<DocStudio::AiCanvas::AutonomousNotebookAgent> liveAiAgent;
    std::string lastAiAgentDiagUtf8;
    std::string lastYoutubeFallbackUrlUtf8;
    HFONT hUiFont = nullptr;
    HFONT hUiBoldFont = nullptr;
    HFONT hUiSmallFont = nullptr;
    HFONT hUiTitleFont = nullptr;
    HBRUSH hSearchBgBrush = nullptr;
    HDC hTopBufDc = nullptr;
    HBITMAP hTopBufBmp = nullptr;
    int topBufW = 0;
    int topBufH = 0;
    HDC hBotBufDc = nullptr;
    HBITMAP hBotBufBmp = nullptr;
    int botBufW = 0;
    int botBufH = 0;

    // Appearance & chrome layout state
    UiGlass::GlassSettings glassSettings{};
    bool& sidebarVisible = parity.Sesion().paneles.barraLateralVisible;
    bool& inspectorVisible = parity.Sesion().paneles.inspectorVisible;
    int& inspectorTab = parity.Sesion().paneles.pestanaInspector;
    bool& searchVisible = parity.Sesion().paneles.busquedaVisible;
    bool& appearancePopoverOpen = parity.Sesion().paneles.popoverAparienciaAbierto;
    bool draggingOpacitySlider = false;
    RECT appearancePopoverRc{};
    RECT opacityTrackRc{};
    std::vector<GlassCapsuleGroup> toolbarCapsules;
    std::vector<InspectorHitBtn> inspectorHits;
    std::vector<InspectorHitBtn> sidebarHits;
    std::vector<InspectorHitBtn> statusHits;
    std::vector<RECT> sidebarNavRects;
    int sidebarContentScrollY = 0;
    int sidebarMaxScrollY = 0;
    int sidebarHoverIdx = -1;
    int inspectorScrollY = 0;
    int inspectorMaxScrollY = 0;
    int inspectorHoverIdx = -1;
    std::string academicStatusUtf8 = "Conecta tu cuenta para ver cursos y entregas";
    std::string scheduleSummaryUtf8 = "Listo para planificar tu semestre";
    int cliTecPreviewSection = -1;
    int cliTecPreviewSubView = 0;
    int cliTecPreviewInnerTab = 0;

    // Single source of truth references into parity.Sesion()
    DocumentModel& doc = parity.Sesion().doc;
    CommandStack& cmdStack = parity.Sesion().cmdStack;
    Camera2D& camera = parity.Sesion().camera;
    PageRenderCache pageCache{ 64ull * 1024ull * 1024ull };
    D2DRenderer renderer;
    NativeVideoPlayer videoPlayer;
    WebView2HtmlHost htmlHost;
    Tutor::StudioTutorPanel tutorPanel;
    std::uint64_t activeHtmlObjectId = 0;
    ObjectTarget activeHtmlTarget{ true, 0 };
    HANDLE hCasioWatchStop = nullptr;
    std::thread casioWatchThread;
    bool timerGifActive = false;
    bool timerPomoActive = false;
    bool timerVideoActive = false;
    bool timerSyncActive = false;
    UINT currentGifTimerMs = 0;
    bool isMinimized = false;
    bool showcaseMediaCli = false;
    std::uint64_t asyncGen = 1;
    std::vector<AnnotationObject>& objectClipboard = parity.Sesion().objectClipboard;
    DocPoint& lastContextWorldPt = parity.Sesion().lastContextWorldPt;
    bool& hasLastContextWorldPt = parity.Sesion().hasLastContextWorldPt;
    std::string lastContextInlineUrlUtf8;
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
    GeminiNotebook::GeminiNotebookSyncStore gnStore;
    bool gnStoreLoaded = false;
#endif
#ifdef DOC_STUDIO_HAS_ACADEMIC
    std::unique_ptr<DocStudio::TecDigital::TecAcademicStore> tecStore;
#endif
    DocRect lastSnipRectWorld{};
    std::vector<DocPoint> lastSnipPolyWorld;
    bool hasLastSnipRegion = false;

    std::wstring& currentDocPath = parity.Sesion().currentDocPath;
    std::string& activePdfSourcePathUtf8 = parity.Sesion().activePdfSourcePathUtf8;
    std::string& statusBannerUtf8 = parity.Sesion().statusBannerUtf8;

    ToolKind activeTool = ToolKind::Pen;
    DocColor& penColor = parity.Sesion().penColor;
    double& penWidth = parity.Sesion().penWidth;
    InkPenStyle& penStyle = parity.Sesion().penStyle;
    EraserActionMode& eraserActionMode = parity.Sesion().eraserActionMode;
    bool& snapToGrid = parity.Sesion().snapToGrid;
    double& penOpacity = parity.Sesion().penOpacity;

    // Interactive gesture & direct canvas manipulation state
    bool panning = false;
    POINT lastPanPt{};
    POINT panStartPt{};
    bool panMoved = false;
    bool rbuttonMoved = false;
    POINT rbuttonDownPt{};
    bool drawing = false;
    bool draftIsCanvas = false;
    std::size_t draftPageIdx = 0;
    AnnotationObject draftObj{};
    DocPoint draftAnchorWorld{};
    bool hasDraftCrop = false;
    DocRect draftCropPageLocal{};

    CanvasManip::ActiveTransformDrag transformDrag{};
    bool pdfSelectingText = false;
    std::size_t pdfSelPage = 0;
    DocPoint pdfSelAnchorLocal{};
    DocRect pdfSelRectLocal{};
    std::string lastSelectedPdfTextUtf8;

    ULONGLONG lastPenInputTickMs = 0;
    bool barrelTempLasso = false;
    bool invertedTempEraser = false;
    ToolKind savedToolBeforeStylusMod = ToolKind::Pen;

    HWND hwndInlineEdit = nullptr;
    std::uint64_t inlineEditObjId = 0;
    ObjectTarget inlineEditTarget{};

    struct OpenDocTab {
        std::wstring path;
        std::vector<std::uint8_t> serializedCudoc;
        Camera2D cam{};
        std::string title;
    };
    std::vector<OpenDocTab> tabs;
    std::size_t activeTabIdx = 0;
    bool& splitViewActive = parity.Sesion().paneles.vistaDividida;
    bool& splitViewVertical = parity.Sesion().paneles.vistaDivididaVertical;
    bool splitPanning = false;
    Camera2D& splitCamera = parity.Sesion().splitCamera;
    bool& graphLocalMode = parity.Sesion().graphLocalMode;
    GraphFilterOptions& graphFilter = parity.Sesion().graphFilter;
    bool hasHoverPreview = false;
    DocPoint hoverPreviewScreenPt{};
    std::string hoverPreviewTitleUtf8;
    std::string hoverPreviewExcerptUtf8;
    bool studyTimerRunning = false;
    ULONGLONG lastStudyClockMs = 0;
    ULONGLONG lastPointerTapTickMs = 0;
    DocPoint lastPointerTapScreenPt{};
    std::uint32_t animationTick = 0;
    std::uint64_t autoSyncTickCounter = 0;
    std::string autoSyncPassphraseUtf8;
    FloatingInkToolbarState& floatingInkToolbar = parity.Sesion().floatingInkToolbar;
    NotebookVault& vault = parity.Sesion().vault;
    KnowledgeVault& knowledgeVault = parity.Sesion().knowledgeVault;
    StructuredDatabase& activeDatabase = parity.Sesion().activeDatabase;
    int& activeDbViewCycle = parity.Sesion().activeDbViewCycle;
    FlexcilStudyOverlay& flexcilOverlay = parity.Sesion().flexcilOverlay;
    ZoomWritingBoxState& zoomWritingBox = parity.Sesion().zoomWritingBox;
    LibraryContentViewsManager& contentViews = parity.Sesion().contentViews;
    AnchoredCommentThreadManager& commentThreads = parity.Sesion().commentThreads;
    CollaborationPermissionManager& permissions = parity.Sesion().permissions;
    AutomationRuleEngine& automations = parity.Sesion().automations;
    StudioUiPreferences& uiPrefs = parity.Sesion().uiPrefs;
    AiProviderVault& aiVault = parity.Sesion().aiVault;
    SpeechSynthesizerWin32 speechSynth;
    PomodoroTimerState& pomodoro = parity.Sesion().pomodoro;
    double readingRulerCursorY = 260.0;
    KeymapProfile& keymapProfile = parity.Sesion().keymapProfile;
    LanRemote::LanCollabHttpServer lanServer;
    CommandPaletteRegistry commandPalette;
    ReusableElementLibrary& snippetLibrary = parity.Sesion().snippetLibrary;
    GraphViewData& activeGraphView = parity.Sesion().activeGraphView;
    bool& graphOverlayVisible = parity.Sesion().paneles.grafoVisible;
    bool& readingViewMode = parity.Sesion().paneles.modoLectura;
    bool& dbPanelVisible = parity.Sesion().paneles.panelBaseVisible;
    bool& commentsPanelVisible = parity.Sesion().paneles.panelComentariosVisible;
    std::uint64_t& selectedCommentThreadId = parity.Sesion().selectedCommentThreadId;
    bool& audioTimelineVisible = parity.Sesion().paneles.lineaAudioVisible;
    bool drawingInZoomBox = false;
    std::string& docYamlFrontmatterUtf8 = parity.Sesion().docYamlFrontmatterUtf8;
    std::vector<NoteProperty>& docProperties = parity.Sesion().docProperties;
    std::vector<std::string>& docAliasesUtf8 = parity.Sesion().docAliasesUtf8;
    std::vector<std::string>& docTagsUtf8 = parity.Sesion().docTagsUtf8;
    std::string cachedReadingTextUtf8;
    std::vector<RECT> docTabRects;
    PageVersionHistory& versionHistory = parity.Sesion().versionHistory;
    SecondaryProjectorWindow projectorWnd;
    bool& examModeLocked = parity.Sesion().examModeLocked;
    std::string& examPinUtf8 = parity.Sesion().examPinUtf8;
    bool& aiOfflineOnly = parity.Sesion().aiOfflineOnly;

    std::uint64_t& selectedObjectId = parity.Sesion().selectedObjectId;
    bool& selectedIsCanvas = parity.Sesion().selectedIsCanvas;
    std::size_t& selectedPageIndex = parity.Sesion().selectedPageIndex;
    std::vector<std::uint64_t>& lassoSelectedIds = parity.Sesion().lassoSelectedIds;
    std::vector<SearchMatch>& searchMatches = parity.Sesion().searchMatches;
    std::size_t& activeSearchIdx = parity.Sesion().activeSearchIdx;
    std::string& lastSearchQueryUtf8 = parity.Sesion().lastSearchQueryUtf8;
    std::size_t& activePageIndex = parity.Sesion().activePageIndex;
    int sidebarScrollPos = 0;

    bool& snapShapes = parity.Sesion().snapShapes;
    bool& scribbleEraseEnabled = parity.Sesion().scribbleEraseEnabled;
    bool& showExperimental = parity.Sesion().showExperimental;
    double& penStabilization = parity.Sesion().penStabilization;
    bool& presenterMode = parity.Sesion().paneles.modoPresentador;
    bool& replayActive = parity.Sesion().replayActive;
    std::uint64_t& replayCursorMs = parity.Sesion().replayCursorMs;
    std::uint64_t& replayMaxMs = parity.Sesion().replayMaxMs;
    LaserPointerState& laserPointer = parity.Sesion().laserPointer;
    std::uint64_t strokeOriginEpochMs = 0;
    AudioTimelineSession& audioSession = parity.Sesion().audioSession;
    VaultFullTextIndex& ftsIndex = parity.Sesion().ftsIndex;
    StudyDeck& activeDeck = parity.Sesion().activeDeck;
    std::size_t& activeDeckCursor = parity.Sesion().activeDeckCursor;

    bool& minimapVisible = parity.Sesion().paneles.minimapaVisible;
    bool& focusMode = parity.Sesion().paneles.modoConcentracion;
    bool hasPredictedTip = false;
    RulerState& rulerState = parity.Sesion().rulerState;
    EraserFilterMode& eraserFilterMode = parity.Sesion().eraserFilterMode;
    bool showcaseStemCli = false;

    std::vector<RECT> buttonRects;
    std::vector<ToolbarBtn> buttons;
    int hoveredButton = -1;

    std::wstring& sessionDraftPath = parity.Sesion().sessionDraftPath;
    bool timerDraftActive = false;

    // CLI automation state
    bool smokeTestMode = false;
    bool testDpiCycleCli = false;
    UINT currentDpi = 96;
    int dpiCycleTransitions = 0;
    std::wstring screenshotOutPath;
    int initialPage1Based = 1;
    std::string cliCalcCardSpec;

    // MCP Stealth Background GUI & Live IPC state
    bool backgroundStealth = false;
    bool noProfileWrite = false;
    int cliWinWidth = 0;
    int cliWinHeight = 0;
    std::string mcpPipeNameUtf8;
    std::unique_ptr<Mcp::McpGuiPipeServer> mcpPipeServer;
    HANDLE mcpShutdownEvent = nullptr;
};

// Synchronizes mirror fields (activeTool, glassSettings, hardwareGpuEnabled) between Win32 and parity.Sesion()
inline void SyncGuiToParity(StudioAppState* st) noexcept {
    if (!st) return;
    st->parity.Sesion().herramientaActiva = static_cast<CuadernU::Core::HerramientaActiva>(static_cast<int>(st->activeTool));
    st->parity.Sesion().apariencia.modo = static_cast<int>(st->glassSettings.mode);
    st->parity.Sesion().apariencia.opacidadVidrio = st->glassSettings.userOpacitySlider;
    st->parity.Sesion().apariencia.reducirTransparencia = st->glassSettings.reduceTransparency;
    st->parity.Sesion().apariencia.aumentarContraste = st->glassSettings.increaseContrast;
    st->parity.Sesion().apariencia.reducirMovimiento = st->glassSettings.reduceMotion;
    st->parity.Sesion().hardwareGpuEnabled = st->renderer.IsHardwareAccelerationEnabled();
}

inline void SyncParityToGui(StudioAppState* st) noexcept {
    if (!st) return;
    st->activeTool = static_cast<ToolKind>(static_cast<int>(st->parity.Sesion().herramientaActiva));
    const int m = std::clamp(st->parity.Sesion().apariencia.modo, 0, 2);
    st->glassSettings.mode = static_cast<UiGlass::AppearanceMode>(m);
    st->glassSettings.userOpacitySlider = std::clamp(st->parity.Sesion().apariencia.opacidadVidrio, 0.0f, 1.0f);
    st->glassSettings.reduceTransparency = st->parity.Sesion().apariencia.reducirTransparencia;
    st->glassSettings.increaseContrast = st->parity.Sesion().apariencia.aumentarContraste;
    st->glassSettings.reduceMotion = st->parity.Sesion().apariencia.reducirMovimiento;
    if (st->renderer.IsHardwareAccelerationEnabled() != st->parity.Sesion().hardwareGpuEnabled) {
        st->renderer.SetHardwareAcceleration(st->parity.Sesion().hardwareGpuEnabled);
    }
}

// ---------------- Cross-TU Declarations (Modularized Win32 Shell) ----------------

// studio_chrome_wnd.cpp
std::wstring GetFileExtLower(const std::wstring& path);
bool ShowOpenDialog(HWND owner, const wchar_t* title, const COMDLG_FILTERSPEC* specs, UINT specCount, std::vector<std::wstring>& outPaths, bool multiSelect, const wchar_t* initialFolder = nullptr);
bool ShowSaveDialog(HWND owner, const wchar_t* title, const COMDLG_FILTERSPEC* specs, UINT specCount, const wchar_t* defExt, const wchar_t* defName, std::wstring& outPath);
LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
bool ShowTextPrompt(HWND owner, const wchar_t* title, const wchar_t* label1, std::wstring& val1, const wchar_t* label2 = nullptr, std::wstring* val2 = nullptr, bool multiline = false, bool passwordMask = false);
bool CaptureWindowToPng(HWND hwnd, const std::wstring& outPath);
bool CaptureStudioCombinedToPng(StudioAppState* st, const std::wstring& outPath);
void RefreshActivePageFromCamera(StudioAppState* st);
void CenterCameraOnPage(StudioAppState* st, std::size_t pageIdx);
void CenterCameraOnWorldRect(StudioAppState* st, const DocRect& worldBox);
void UpdateWindowTitle(StudioAppState* st);
ObjectTarget CurrentTarget(const StudioAppState* st) noexcept;
void NextCardPlacement(const StudioAppState* st, double& outX, double& outY) noexcept;
std::uint64_t CurrentStrokeRelMs(StudioAppState* st) noexcept;
void RebuildScaledUiFonts(StudioAppState* st);
DocumentExtensionBundle BuildExtensionBundle(StudioAppState* st);
void PersistStudioProfileNow(StudioAppState* st);
void RefreshExperimentalVisibility(StudioAppState* st);
UINT TrackStudioPopupMenu(StudioAppState* st, HMENU menu, POINT pt, bool alignRight);
void LoadStudioProfileAtStartup(StudioAppState* st);
void RebuildReadingViewText(StudioAppState* st);
void PropagateSyncedBlocksInDocAndVault(StudioAppState* st, const std::string& editedTextUtf8);
bool IsDocumentLockedForEdit(StudioAppState* st);
void PopulateViewportOverlay(const StudioAppState* st, ViewportOverlayState& ov);
void ApplyCliCalcCardSpec(StudioAppState* st);
void RebuildToolbarButtons(StudioAppState* st);
bool IsToolbarButtonChecked(const StudioAppState* st, WORD id);
void LayoutMainChildren(StudioAppState* st);
void InvalidateRibbonOnly(StudioAppState* st);
void InvalidateStatusOnly(StudioAppState* st);
void InvalidateViewportOnly(StudioAppState* st);
void InvalidateViews(StudioAppState* st);
bool IsAnimatedGifObject(const DocumentModel& doc, const AnnotationObject& obj);
void SyncActiveHtmlBounds(StudioAppState* st);
bool IsAutomationRun(const StudioAppState* st) noexcept;
void SyncDynamicTimers(StudioAppState* st);
void TrimApplicationMemoryNow(StudioAppState* st, bool aggressive);
void StartCasioInboxWatcher(StudioAppState* st);
void StopCasioInboxWatcher(StudioAppState* st);
std::wstring ResolveVideoPathOnDisk(const StudioAppState* st, const AnnotationObject& obj);
std::wstring GetCuadernUDataDir();
std::wstring GetPersistentUndoPath(const StudioAppState* st);
void SavePersistentUndoAndTruncateWal(StudioAppState* st);
void TryLoadPersistentUndo(StudioAppState* st);
void AppendWalMutation(StudioAppState* st, const std::string& opTag);
const char* PaperPatternLabelUtf8(PaperPattern pat) noexcept;
GuiDialogs::PromptFn MakePromptAdapter(StudioAppState* st);
GuiDialogs::PasswordPromptFn MakePasswordPromptAdapter(StudioAppState* st);
void CommitInlineTextEdit(StudioAppState* st, bool save);
void BeginInlineTextEdit(StudioAppState* st, ObjectTarget tgt, const AnnotationObject& obj);
void SaveActiveTabSnapshot(StudioAppState* st);
void SwitchToDocTab(StudioAppState* st, std::size_t newIdx);
void AddNewDocTab(StudioAppState* st, bool quickNote);
void PollCasioIpcInbox(StudioAppState* st);
bool SnipWorldRegionAsImage(StudioAppState* st, const DocRect& worldRect, const std::vector<DocPoint>* optionalPolyWorld = nullptr);
std::filesystem::path DraftsDirectory();
std::wstring DocumentDisplayName(const StudioAppState* st);
std::wstring MakeDraftFileName(const wchar_t* prefix, const std::wstring& title);
bool WriteDocumentCopy(StudioAppState* st, const std::wstring& target);
void DiscardSessionDraft(StudioAppState* st);
void AutosaveSessionDraft(StudioAppState* st);
void KeepDiscardedCopy(StudioAppState* st);
void KeepInactiveTabsAsDrafts(StudioAppState* st);
bool ConfirmUnsavedChanges(StudioAppState* st, const wchar_t* beforeWhat);
void PruneOldDrafts();
bool IsCuadernUProcessAlive(DWORD pid);
bool OpenDraftAsUnsaved(StudioAppState* st, const std::wstring& draftPath);
void OfferDraftsFromPreviousSession(StudioAppState* st);
void UpdateAppearanceFromPoint(StudioAppState* st, POINT pt, bool isDrag);
void PaintAppearancePopoverOnHdc(StudioAppState* st, HDC hdcTarget, int clientW, int clientH);
LRESULT CALLBACK SidebarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
LRESULT CALLBACK InspectorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
LRESULT CALLBACK CalcPanelWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
LRESULT CALLBACK QuickPhotoTrayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void RunQuickPhotoTrayDialog(StudioAppState* st, const wchar_t* captureOutPathW = nullptr);
void SyncVitralCompositorHwMode(StudioAppState* st, bool enableHw);
void PaintRibbonAndStatus(StudioAppState* st, HDC hdc);

// studio_win32_cmd_bridge.cpp
void ExecuteToolbarCommand(StudioAppState* st, WORD id);

// studio_viewport_wnd.cpp
bool PointHitsAnnotation(const AnnotationObject& obj, double lx, double ly, double tolWorld);
std::vector<std::uint64_t> CollectHits(StudioAppState* st, bool isCanvas, std::size_t pageIdx, double lx, double ly, double tol, bool includeLockedInPlace = false);
LRESULT CALLBACK ViewportWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

// studio_mcp_gui_dispatch.cpp
nlohmann::json HandleMcpGuiDispatch(StudioAppState* st, const nlohmann::json& req);

// main_studio.cpp
bool OpenDocumentFile(StudioAppState* st, const std::wstring& path, std::string* outErr = nullptr);
LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

} // namespace DocStudio::App
