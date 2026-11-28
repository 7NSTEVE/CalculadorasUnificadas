#pragma once

#include "job_system.hpp"
#include "permissions.hpp"

#include "../bridge/calc_quick_panel.hpp"
#include "../core/accessibility_engine.hpp"
#include "../core/ai_provider_vault.hpp"
#include "../core/audio_timeline.hpp"
#include "../core/camera.hpp"
#include "../core/collaboration_publish_sync.hpp"
#include "../core/command_stack.hpp"
#include "../core/crdt_sync_engine.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"
#include "../core/ink_engine.hpp"
#include "../core/keymap_config.hpp"
#include "../core/knowledge_graph.hpp"
#include "../core/notebook_vault.hpp"
#include "../core/phase3_parity_extensions.hpp"
#include "../core/smart_script_reflow.hpp"
#include "../core/structured_database.hpp"
#include "../core/studio_profile_store.hpp"
#include "../core/study_assistant_tools.hpp"
#include "../core/matrix_full_parity_engine.hpp"
#include "../core/whiteboard_and_geometry.hpp"
#include "../integrations/academic_ingestion/ingestion_center.hpp"
#include "../math/handwritten_math_engine.hpp"
#include "../media/youtube_native_engine.hpp"
#include "../pdf/flexcil_study_overlay.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace CuadernU::Core {

enum class HerramientaActiva : std::uint8_t {
    Mano = 0,
    Lapiz,
    Resaltador,
    Borrador,
    Lazo,
    Laser,
    Rectangulo,
    Flecha,
    Texto,
    Recorte
};

std::string HerramientaActivaToString(HerramientaActiva h);
HerramientaActiva ParseHerramientaActiva(const std::string& s, HerramientaActiva fallback = HerramientaActiva::Lapiz);

struct PlumaFavorita {
    std::string nombre;
    DocStudio::InkPenStyle estilo = DocStudio::InkPenStyle::Fountain;
    std::string colorHex = "#1A73E8FF";
    double grosor = 2.6;
    double opacidad = 1.0;
};

struct AparienciaEstado {
    int modo = 0; // 0 = claro, 1 = oscuro, 2 = alto_contraste
    float opacidadVidrio = 0.36f;
    bool reducirTransparencia = false;
    bool aumentarContraste = false;
    bool reducirMovimiento = false;
};

struct EstadoPanelesUi {
    bool barraLateralVisible = true;
    bool inspectorVisible = false;
    int pestanaInspector = 0; // 0=Tinta/Obj, 1=Boveda/BD, 2=STEM, 3=IA/Estudio, 4=A11y/Rend, 5=Capas/Academico
    bool busquedaVisible = false;
    bool popoverAparienciaAbierto = false;
    bool panelBaseVisible = false;
    bool panelComentariosVisible = false;
    bool grafoVisible = false;
    bool modoLectura = false;
    bool minimapaVisible = false;
    bool modoConcentracion = false;
    bool modoPresentador = false;
    bool vistaDividida = false;
    bool vistaDivididaVertical = false;
    bool lineaAudioVisible = false;
};

struct PestanaDocumento {
    std::wstring ruta;
    std::vector<std::uint8_t> cudocSerializado;
    DocStudio::Camera2D camara{};
    std::string titulo;
};

struct EventoSesion {
    std::uint64_t secuencia = 0;
    std::uint64_t timestampMs = 0;
    std::string tipo;
    nlohmann::json datos = nlohmann::json::object();
};

// Sesion completa de documento y estado de aplicacion SIN ventana (reutilizada por Win32, CLI, MCP y futuro Vitral/iPad)
struct SesionDocumento {
    SesionDocumento();

    // Documento e historial (deshacer ilimitado con fronteras)
    DocStudio::DocumentModel doc;
    DocStudio::CommandStack cmdStack{ 0 }; // 0 = ilimitado
    DocStudio::Camera2D camera;
    DocStudio::Camera2D splitCamera;

    // Estado de tinta y herramienta
    HerramientaActiva herramientaActiva = HerramientaActiva::Lapiz;
    DocStudio::DocColor penColor = DocStudio::DocColor::RGBA(26, 115, 232, 255);
    double penWidth = 2.6;
    DocStudio::InkPenStyle penStyle = DocStudio::InkPenStyle::Fountain;
    double penOpacity = 1.0;
    double penStabilization = 0.65;
    std::vector<PlumaFavorita> plumasFavoritas;
    DocStudio::EraserActionMode eraserActionMode = DocStudio::EraserActionMode::WholeStroke;
    DocStudio::EraserFilterMode eraserFilterMode = DocStudio::EraserFilterMode::All;
    bool snapToGrid = false;
    bool snapShapes = DocStudio::InkEngine::kSnapShapesDefault;
    bool scribbleEraseEnabled = DocStudio::InkEngine::kScribbleEraseDefault;
    bool showExperimental = false;

    // Seleccion, navegacion y busqueda
    std::size_t activePageIndex = 0;
    std::uint64_t selectedObjectId = 0;
    bool selectedIsCanvas = false;
    std::size_t selectedPageIndex = 0;
    std::vector<std::uint64_t> lassoSelectedIds;
    std::vector<DocStudio::AnnotationObject> objectClipboard;
    std::vector<DocStudio::SearchMatch> searchMatches;
    std::size_t activeSearchIdx = 0;
    std::string lastSearchQueryUtf8;
    DocStudio::DocPoint lastContextWorldPt{ 80.0, 80.0 };
    bool hasLastContextWorldPt = false;

    // Preferencias, apariencia y paneles
    DocStudio::StudioUiPreferences uiPrefs{};
    AparienciaEstado apariencia{};
    EstadoPanelesUi paneles{};
    DocStudio::KeymapProfile keymapProfile = DocStudio::KeymapProfile::Default();

    // Subsistemas de dominio
    DocStudio::RulerState rulerState{};
    DocStudio::LaserPointerState laserPointer{};
    DocStudio::ZoomWritingBoxState zoomWritingBox{};
    DocStudio::FloatingInkToolbarState floatingInkToolbar{};
    DocStudio::FlexcilStudyOverlay flexcilOverlay;
    DocStudio::AnchoredCommentThreadManager commentThreads;
    DocStudio::StructuredDatabase activeDatabase{ "db_estudio", "Proyectos y Tareas" };
    int activeDbViewCycle = 0;
    DocStudio::CollaborationPermissionManager permissions;
    DocStudio::AutomationRuleEngine automations;
    DocStudio::StudyDeck activeDeck;
    std::size_t activeDeckCursor = 0;
    DocStudio::AudioTimelineSession audioSession;
    DocStudio::VaultFullTextIndex ftsIndex;
    DocStudio::NotebookVault vault;
    DocStudio::KnowledgeVault knowledgeVault;
    DocStudio::LibraryContentViewsManager contentViews;
    DocStudio::ReusableElementLibrary snippetLibrary;
    DocStudio::AiProviderVault aiVault;
    DocStudio::PomodoroTimerState pomodoro{};
    DocStudio::PageVersionHistory versionHistory;
    DocStudio::GraphViewData activeGraphView;
    bool graphLocalMode = false;
    DocStudio::GraphFilterOptions graphFilter{};

    // Metadatos del documento y pestanas
    std::wstring currentDocPath;
    std::string activePdfSourcePathUtf8;
    std::string statusBannerUtf8 = "CuadernU listo";
    std::vector<PestanaDocumento> tabs;
    std::size_t activeTabIdx = 0;
    std::string docYamlFrontmatterUtf8;
    std::vector<DocStudio::NoteProperty> docProperties;
    std::vector<std::string> docAliasesUtf8;
    std::vector<std::string> docTagsUtf8;
    bool examModeLocked = false;
    std::string examPinUtf8;
    bool aiOfflineOnly = true;
    bool replayActive = false;
    std::uint64_t replayCursorMs = 0;
    std::uint64_t replayMaxMs = 1;
    std::uint64_t selectedCommentThreadId = 0;
    bool hardwareGpuEnabled = false;
    bool tutorVoiceActive = false;

    // Autoguardado con espera tras la ultima edicion (sin temporizador fijo en reposo)
    std::wstring sessionDraftPath;
    std::uint64_t lastEditSteadyMs = 0;
    std::uint64_t lastAutosaveSteadyMs = 0;
    bool draftDirtyPending = false;
    std::uint64_t autosaveDebounceMs = 3000;

    // Infraestructura Fase 1: permisos, bitacora y trabajos en 2o plano
    GestorPermisos gestorPermisos;
    BitacoraAgente bitacora;
    ServicioTrabajos trabajos;

    // Subsistemas Fase 3: ingesta academica, YouTube nativo, CRDT, jerarquia y localizacion
    DocStudio::AcademicIngestion::AcademicIngestionCenter ingestionCenter;
    DocStudio::YoutubeNative::NativeYoutubeSession youtubeSession;
    DocStudio::CrdtSync::CrdtNotebookReplica crdtReplica{ "win_local", "nb_active" };
    DocStudio::Phase3Ext::NotebookHierarchyManager hierarchy;
    DocStudio::Phase3Ext::LocalizationCatalog localization;
    bool agentStopRequested = false;
    std::vector<std::uint64_t> lastAgentCreatedObjectIds;

    // Subsistema Fase 4 (4.1-bis): panel rapido de las 4 calculadoras Casio
    DocStudio::CalcBridge::CalcQuickPanelController calcQuickPanel;

    // Subsistemas de paridad completa de matriz (matematica manuscrita, portadas, ortografia, IA, interop, equipo)
    DocStudio::ParityEngine::NotebookCoverSpec activeCover{};
    std::string noteLanguageCode = "es-CR";
    bool horizontalScrollMode = false;
    DocStudio::ParityEngine::CustomAgentSkillsEngine aiSkills;
    DocStudio::ParityEngine::SandboxedPluginRegistry pluginRegistry;
    DocStudio::ParityEngine::CollabWorkspaceManager collabWorkspace;

    // Hook opcional para que la GUI (Win32 o futuro Vitral) reaccione a cambios
    std::function<void(const std::string& reason)> onStateChanged;

    // Helpers de objetivo / edicion
    DocStudio::ObjectTarget CurrentTarget() const noexcept;
    void NextCardPlacement(double& outX, double& outY) const noexcept;
    bool IsDocumentLockedForEdit() const noexcept;

    // Documentos y borradores sin ventana
    DocStudio::DocumentExtensionBundle BuildExtensionBundle();
    void PackExtensionsToDoc();
    void UnpackExtensionsFromDoc();
    bool AbrirArchivoHeadless(const std::wstring& path, std::string* outErr = nullptr);
    bool GuardarDocumentoHeadless(const std::wstring& path, std::string* outErr = nullptr);

    void MarcarEdicion(std::uint64_t nowSteadyMs = 0);
    bool DebeGuardarBorrador(std::uint64_t nowSteadyMs = 0) const noexcept;
    bool GuardarBorradorSiPendiente(const std::wstring& draftsDir, std::string* outErr = nullptr);
    void DescartarBorrador();

    // Pestanas sin ventana
    void GuardarInstantaneaPestanaActiva();
    void CambiarAPestana(std::size_t idx);
    void AgregarNuevaPestana(bool notaRapida = false);

    // Eventos observables por agentes (sin polling constante)
    std::uint64_t EmitirEvento(const std::string& tipo, nlohmann::json datos = nlohmann::json::object());
    std::uint64_t SuscribirEventos(std::vector<std::string> tipos, std::function<void(const EventoSesion&)> cb);
    bool CancelarSuscripcion(std::uint64_t subId);
    std::vector<EventoSesion> LeerEventosDesde(std::uint64_t desdeSecuencia, std::size_t limite = 64) const;

    // Descripcion completa del estado para agentes (estado.describir)
    nlohmann::json DescribirEstadoJson() const;

    static std::string FormatColorHex(DocStudio::DocColor c);
    static DocStudio::DocColor ParseColorHex(const std::string& s, DocStudio::DocColor fallback);
    static std::uint64_t NowSteadyMs();

private:
    struct Suscripcion {
        std::uint64_t id = 0;
        std::vector<std::string> tipos;
        std::function<void(const EventoSesion&)> cb;
    };

    mutable std::mutex eventosMtx_;
    std::vector<EventoSesion> eventos_;
    std::uint64_t nextEventoSeq_ = 1;
    std::vector<Suscripcion> suscripciones_;
    std::uint64_t nextSubId_ = 1;
};

} // namespace CuadernU::Core
