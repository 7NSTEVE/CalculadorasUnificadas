cmake_minimum_required(VERSION 3.20)
project(CuadernU LANGUAGES C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../tools/cmake/C23Cpp23Standards.cmake")

find_package(ZLIB REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)

# Unified pure C++ engine harvested from sibling CuadernU/nativo/tinta/nucleo
add_library(tinta_nucleo STATIC
    tinta_core/tinta.cpp
    tinta_core/elementos.cpp
    tinta_core/documento.cpp
    tinta_core/edicion.cpp
    tinta_core/formas.cpp
    tinta_core/archivo.cpp
    tinta_core/grabacion.cpp
    tinta_core/reproduccion.cpp
    tinta_core/lienzo_avanzado.cpp
    tinta_core/ingenieria.cpp
    tinta_core/circuitos.cpp
    tinta_core/matematicas_avanzadas.cpp
    tinta_core/importar.cpp
    tinta_core/ajustes.cpp
    tinta_core/api.cpp
    tinta_core/almacen.cpp
    tinta_core/buscador.cpp
    tinta_core/buscador_api.cpp
    tinta_core/clip.cpp
    tinta_core/cronologia.cpp
    tinta_core/duplicacion.cpp
    tinta_core/estado_sesion.cpp
    tinta_core/exportador.cpp
    tinta_core/foco.cpp
    tinta_core/ia_local.cpp
    tinta_core/matematicas.cpp
    tinta_core/pdf.cpp
    tinta_core/perspectiva.cpp
    tinta_core/simulador.cpp
    tinta_core/transaccion_historial.cpp
    tinta_core/transaccion_historial_api.cpp
    tinta_core/unidades.cpp
)
target_compile_features(tinta_nucleo PRIVATE cxx_std_23)
target_include_directories(tinta_nucleo PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/tinta_core")
if(MSVC)
    target_compile_options(tinta_nucleo PRIVATE /utf-8 /EHsc /W2)
endif()

set(DOC_CORE_SOURCES
    core/spatial_index.cpp
    core/page_layout.cpp
    core/zip_container.cpp
    core/document_model.cpp
    core/command_stack.cpp
    core/cudoc_storage.cpp
    core/cudoc_v2/cudoc_v2.cpp
    core/global_fts_index.cpp
    core/whiteboard_and_geometry.cpp
    core/airdrop_windows_receiver.cpp
    core/matrix_full_parity_engine.cpp
    core/crdt_sync_engine.cpp
    core/phase3_parity_extensions.cpp
    core/ink_engine.cpp
    core/knowledge_graph.cpp
    core/notebook_vault.cpp
    core/structured_database.cpp
    core/smart_script_reflow.cpp
    core/collaboration_publish_sync.cpp
    core/audio_timeline.cpp
    core/studio_profile_store.cpp
    core/ai_provider_vault.cpp
    core/accessibility_engine.cpp
    core/study_assistant_tools.cpp
    math/engineering_cas.cpp
    math/handwritten_math_engine.cpp
    math/reactive_math_chemistry.cpp
    math/stem_superpowers.cpp
    math/tex_svg_engine.cpp
    circuit/mna_solver.cpp
    bridge/calc_bridge.cpp
    bridge/calc_quick_panel.cpp
    pdf/pdf_parser.cpp
    pdf/pdf_writer.cpp
    pdf/pdf_redactor.cpp
    pdf/pdfium_engine.cpp
    pdf/winrt_adapters.cpp
    pdf/pdf_signer.cpp
    pdf/interop_openxml.cpp
    pdf/table_interop.cpp
    pdf/flexcil_study_overlay.cpp
    interop/notebook_migration_engine.cpp
    interop/universal_formats_clipper.cpp
    interop/notion_markdown.cpp
    interop/printout_engine.cpp
    media/native_video_engine.cpp
    media/youtube_native_engine.cpp
    media/webview2_html_host.cpp
    integrations/academic_ingestion/ingestion_center.cpp
    engine/rhi/vitral_rhi.cpp
    engine/compositor/vitral_compositor.cpp
    engine/three_d/vitral_3d_renderer.cpp
    engine/three_d/physics_scenes_3d.cpp
    engine/three_d/math_plots_and_gltf_3d.cpp
    render/d2d_renderer.cpp
    tutor/tutor_whiteboard_protocol.cpp
    tutor/tutor_document_baker.cpp
    tutor/tutor_sidecar_bridge.cpp
    c_api/cuadernu_sync_clock_c23.c
)

option(CUADERNU_ENABLE_GEMINI_NOTEBOOK "Enable optional decoupled Google Gemini Notebook REST/MCP integration" ON)
if(CUADERNU_ENABLE_GEMINI_NOTEBOOK)
    list(APPEND DOC_CORE_SOURCES
        integrations/gemini_notebook/gemini_notebook_sync_store.cpp
        integrations/gemini_notebook/gemini_notebook_client.cpp
    )
endif()

add_library(DocumentCore STATIC ${DOC_CORE_SOURCES})
target_compile_definitions(DocumentCore PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(CUADERNU_ENABLE_GEMINI_NOTEBOOK)
    target_compile_definitions(DocumentCore PUBLIC DOC_STUDIO_HAS_GEMINI_NOTEBOOK=1)
endif()
if(MSVC)
    target_compile_options(DocumentCore PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(DocumentCore PUBLIC
    tinta_nucleo
    ZLIB::ZLIB
    nlohmann_json::nlohmann_json
    unofficial::sqlite3::sqlite3
    d3d11
    dxgi
    dcomp
    d2d1
    dwrite
    windowscodecs
    crypt32
    ole32
    oleaut32
    comdlg32
    shell32
    user32
    gdi32
    advapi32
    bcrypt
    winmm
    winhttp
    ws2_32
    runtimeobject
    mfplat
    mfreadwrite
    mfuuid
    mf
    shlwapi
    psapi
)

# Zero-WebView architecture (Phase 5): WebView2LoaderStatic.lib is completely retired.
# All 3D physics scenes, YouTube playback, HTML preview cards, and UI run 100% natively via Vitral.

set(ACADEMIC_ENABLE_HORARIOS_TEC ON CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../academic/CMakeLists.txt")
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../academic" "${CMAKE_CURRENT_BINARY_DIR}/academic_build")
endif()

add_library(CuadernuTecIntegration STATIC
    integrations/tec_digital/tec_academic_store.cpp
)
target_compile_definitions(CuadernuTecIntegration PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CuadernuTecIntegration PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuTecIntegration PUBLIC
    DocumentCore
    academic_tec_digital
    academic_horarios_tec
    academic_matricula_tec
    academic_tec_mail_triage
)

add_library(CuadernuAppCore STATIC
    app_core/permissions.cpp
    app_core/job_system.cpp
    app_core/session.cpp
    app_core/settings_registry.cpp
    app_core/command_registry.cpp
    app_core/command_headless_handlers.cpp
    app_core/ui_registry.cpp
    app_core/agent_parity_bridge.cpp
    core/ai_canvas_agent.cpp
)
target_compile_definitions(CuadernuAppCore PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CuadernuAppCore PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuAppCore PUBLIC
    DocumentCore
    CuadernuTecIntegration
)

add_library(CuadernuMcp STATIC
    mcp/mcp_protocol.cpp
    mcp/mcp_server.cpp
    mcp/mcp_gui_ipc.cpp
    mcp/mcp_tools_document.cpp
    mcp/mcp_tools_knowledge.cpp
    mcp/mcp_tools_interop_stem.cpp
    mcp/mcp_tools_academic_ai.cpp
    mcp/mcp_tools_capture_test.cpp
    mcp/mcp_tools_parity.cpp
)
target_compile_definitions(CuadernuMcp PUBLIC DOC_STUDIO_HAS_ACADEMIC=1)
target_compile_definitions(CuadernuMcp PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CuadernuMcp PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuMcp PUBLIC
    DocumentCore
    CuadernuAppCore
    CuadernuTecIntegration
    academic_tec_digital
    academic_horarios_tec
    academic_matricula_tec
    academic_tec_mail_triage
    gdiplus
    dwmapi
    psapi
)

# Fase 5: Motor visual nativo Vitral UI Kit + Windows UI Automation (UIA) enlazado en CuadernU.exe
add_library(CuadernuVitralUi STATIC
    engine/ui/vitral_ui_kit.cpp
    engine/ui/vitral_uia_provider.cpp
)
target_compile_definitions(CuadernuVitralUi PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(CuadernuVitralUi PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuVitralUi PUBLIC
    CuadernuAppCore
    DocumentCore
    CuadernuTecIntegration
    uiautomationcore
)

# Real 4-Casio hardware emulator cores (single source of truth in ../core: fx-570LA X, fx-570VN+, fx-CG50, fx-991CW)
set(CUADERNU_BUILD_STUDIO_FFI OFF CACHE BOOL "" FORCE)
set(BUILD_CORE_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_CG50_BATTERY OFF CACHE BOOL "" FORCE)
if(NOT TARGET casio_nx)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../core" "${CMAKE_CURRENT_BINARY_DIR}/casio_core_build")
endif()

set(CUADERNU_APP_SOURCES
    app/main_studio.cpp
    app/studio_win32_ui_builder.cpp
    app/studio_chrome_wnd.cpp
    app/studio_casio_real_panel.cpp
    app/studio_win32_cmd_bridge.cpp
    app/studio_viewport_wnd.cpp
    app/studio_mcp_gui_dispatch.cpp
    app/studio_tec_digital_dialog.cpp
    app/studio_matricula_tec_dialog.cpp
    app/studio_tutor_panel.cpp
)
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../assets/cuadernu/cuadernu.rc")
    list(APPEND CUADERNU_APP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../assets/cuadernu/cuadernu.rc")
endif()

add_executable(CuadernU WIN32 ${CUADERNU_APP_SOURCES})
target_compile_definitions(CuadernU PRIVATE
    _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1
    CASIO_MONOREPO_ROOT=L"${CMAKE_CURRENT_SOURCE_DIR}/.."
)
if(MSVC)
    target_compile_options(CuadernU PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernU PRIVATE
    DocumentCore
    CuadernuAppCore
    CuadernuVitralUi
    CuadernuTecIntegration
    CuadernuMcp
    academic_tec_digital
    academic_horarios_tec
    academic_matricula_tec
    academic_tec_mail_triage
    casio_nx
    casio_cw2
    casio_cg50
    comctl32
    gdiplus
    dwmapi
    uiautomationcore
)

# Produce DocumentStudio.exe compatibility alias alongside official CuadernU.exe
add_custom_command(TARGET CuadernU POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:CuadernU>"
        "$<TARGET_FILE_DIR:CuadernU>/DocumentStudio.exe"
)

set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
include(InstallRequiredSystemLibraries)
foreach(_crt_dll IN LISTS CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
    if(_crt_dll MATCHES ".*(msvcp140|vcruntime140).*\\.dll$")
        add_custom_command(TARGET CuadernU POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_crt_dll}"
                "$<TARGET_FILE_DIR:CuadernU>"
        )
    endif()
endforeach()

enable_testing()
add_executable(DocumentCoreTest tests/document_core_test.cpp)
target_compile_definitions(DocumentCoreTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(DocumentCoreTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(DocumentCoreTest PRIVATE DocumentCore)
add_dependencies(DocumentCoreTest CuadernU)

set(_studio_manuals_dir "${CMAKE_CURRENT_SOURCE_DIR}/../private_local/manuales")
if(NOT EXISTS "${_studio_manuals_dir}")
    set(_studio_manuals_dir "${CMAKE_CURRENT_SOURCE_DIR}/../manuales")
endif()
add_test(
    NAME DocumentCoreTest
    COMMAND DocumentCoreTest "${_studio_manuals_dir}"
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tinta_core/tests/pruebas.cpp")
    add_executable(TintaNucleoTest tinta_core/tests/pruebas.cpp)
    target_link_libraries(TintaNucleoTest PRIVATE tinta_nucleo)
    if(MSVC)
        target_compile_options(TintaNucleoTest PRIVATE /utf-8 /EHsc /W2)
    endif()
    add_test(NAME TintaNucleoTest COMMAND TintaNucleoTest)
endif()

add_executable(CuadernuInteropTest tests/cuadernu_interop_test.cpp)
target_compile_definitions(CuadernuInteropTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CuadernuInteropTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuInteropTest PRIVATE DocumentCore CuadernuAppCore tinta_nucleo)
add_test(NAME CuadernuInteropTest COMMAND CuadernuInteropTest)

add_executable(PrintoutTest tests/printout_test.cpp)
target_compile_definitions(PrintoutTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(PrintoutTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(PrintoutTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME PrintoutTest COMMAND PrintoutTest "${CMAKE_CURRENT_BINARY_DIR}/printout_fixtures")

add_executable(KnowledgeGraphAndBasesTest tests/knowledge_graph_and_bases_test.cpp)
target_compile_definitions(KnowledgeGraphAndBasesTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(KnowledgeGraphAndBasesTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(KnowledgeGraphAndBasesTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME KnowledgeGraphAndBasesTest COMMAND KnowledgeGraphAndBasesTest "${CMAKE_CURRENT_BINARY_DIR}/m1_m2_report.json")

add_executable(FlexcilSmartScriptAndMathTest tests/flexcil_smart_script_and_math_test.cpp)
target_compile_definitions(FlexcilSmartScriptAndMathTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(FlexcilSmartScriptAndMathTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(FlexcilSmartScriptAndMathTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME FlexcilSmartScriptAndMathTest COMMAND FlexcilSmartScriptAndMathTest "${CMAKE_CURRENT_BINARY_DIR}/m3_m4_m5_report.json")

add_executable(AudioCollabSyncAndClipperTest tests/audio_collab_sync_and_clipper_test.cpp)
target_compile_definitions(AudioCollabSyncAndClipperTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(AudioCollabSyncAndClipperTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AudioCollabSyncAndClipperTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME AudioCollabSyncAndClipperTest COMMAND AudioCollabSyncAndClipperTest "${CMAKE_CURRENT_BINARY_DIR}/m6_m7_m8_report.json")

# Validador de formato de la matriz de 987 requisitos (SOLO valida esquema, IDs y estados;
# no ejecuta las 987 funciones en la aplicacion).
add_executable(MatrixCsvFormatTest tests/matrix_csv_format_test.cpp)
target_compile_definitions(MatrixCsvFormatTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(MatrixCsvFormatTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(MatrixCsvFormatTest PRIVATE DocumentCore)
set(CUADERNU_MATRIX_CSV "" CACHE FILEPATH "Optional override CSV for MatrixCsvFormatTest (defaults to docs/matriz/matriz_987.csv)")
if(CUADERNU_MATRIX_CSV STREQUAL "")
    set(_cuadernu_effective_matrix_csv "${CMAKE_CURRENT_SOURCE_DIR}/../docs/matriz/matriz_987.csv")
else()
    set(_cuadernu_effective_matrix_csv "${CUADERNU_MATRIX_CSV}")
endif()
if(EXISTS "${_cuadernu_effective_matrix_csv}" AND NOT IS_DIRECTORY "${_cuadernu_effective_matrix_csv}")
    add_test(NAME MatrixCsvFormatTest
        COMMAND MatrixCsvFormatTest "${_cuadernu_effective_matrix_csv}")
    set_tests_properties(MatrixCsvFormatTest PROPERTIES LABELS "tracking")
endif()

# Banco de medicion real de Fase 0 (latencia de tinta, RAM/CPU en reposo, PDF 500p, arranque)
add_executable(CuadernuBench
    tests/bench/bench_main.cpp
    tests/bench/ink_latency_bench.cpp
    tests/bench/resource_bench.cpp
    tests/bench/startup_bench.cpp
)
target_compile_definitions(CuadernuBench PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CuadernuBench PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuBench PRIVATE DocumentCore tinta_nucleo psapi)
add_dependencies(CuadernuBench CuadernU)
add_test(NAME CuadernuBenchSelfTest COMMAND CuadernuBench --self-test)

add_executable(RealE2EClosureTest tests/real_e2e_closure_test.cpp)
target_compile_definitions(RealE2EClosureTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(RealE2EClosureTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(RealE2EClosureTest PRIVATE DocumentCore tinta_nucleo)
add_test(
    NAME RealE2EClosureTest
    COMMAND RealE2EClosureTest "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_executable(AiVaultA11yStudyTest tests/ai_vault_a11y_study_test.cpp)
target_compile_definitions(AiVaultA11yStudyTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(AiVaultA11yStudyTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AiVaultA11yStudyTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME AiVaultA11yStudyTest COMMAND AiVaultA11yStudyTest)

add_executable(PerfAndRichMediaTest tests/perf_and_rich_media_test.cpp)
target_compile_definitions(PerfAndRichMediaTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(PerfAndRichMediaTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(PerfAndRichMediaTest PRIVATE DocumentCore tinta_nucleo gdiplus)
add_test(
    NAME PerfAndRichMediaTest
    COMMAND PerfAndRichMediaTest "${CMAKE_CURRENT_SOURCE_DIR}"
)

if(CUADERNU_ENABLE_GEMINI_NOTEBOOK)
    add_executable(GeminiNotebookAndInlineUrlTest tests/gemini_notebook_and_inline_url_test.cpp)
    target_compile_definitions(GeminiNotebookAndInlineUrlTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
        target_compile_options(GeminiNotebookAndInlineUrlTest PRIVATE /W4 /utf-8 /EHsc)
    endif()
    target_link_libraries(GeminiNotebookAndInlineUrlTest PRIVATE DocumentCore tinta_nucleo gdiplus)
    add_test(
        NAME GeminiNotebookAndInlineUrlTest
        COMMAND GeminiNotebookAndInlineUrlTest "${CMAKE_CURRENT_SOURCE_DIR}" "$<TARGET_FILE:CuadernU>"
    )
endif()

add_executable(TecDigitalIntegrationTest tests/tec_digital_integration_test.cpp)
target_compile_definitions(TecDigitalIntegrationTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(TecDigitalIntegrationTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(TecDigitalIntegrationTest PRIVATE CuadernuTecIntegration tinta_nucleo gdiplus)
add_test(
    NAME TecDigitalIntegrationTest
    COMMAND TecDigitalIntegrationTest "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_executable(TutorWhiteboardTest tests/tutor_whiteboard_test.cpp)
target_compile_definitions(TutorWhiteboardTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(TutorWhiteboardTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(TutorWhiteboardTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME TutorWhiteboardTest COMMAND TutorWhiteboardTest)

add_executable(CuadernuMcpServerTest tests/cuadernu_mcp_server_test.cpp)
target_compile_definitions(CuadernuMcpServerTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(CuadernuMcpServerTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuMcpServerTest PRIVATE CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_dependencies(CuadernuMcpServerTest CuadernU)
add_test(
    NAME CuadernuMcpServerTest
    COMMAND CuadernuMcpServerTest "${CMAKE_CURRENT_SOURCE_DIR}" "$<TARGET_FILE:CuadernU>"
)
set_tests_properties(CuadernuMcpServerTest PROPERTIES ENVIRONMENT "MUTATION_MASK=0")

# Que no dañe ni mienta (27-nov-2026): la letra no cambia sola, el resaltador es translúcido de
# verdad y lo simulado queda escondido.
add_executable(InkSafetyHonestyTest tests/ink_safety_honesty_test.cpp)
target_compile_definitions(InkSafetyHonestyTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(InkSafetyHonestyTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(InkSafetyHonestyTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME InkSafetyHonestyTest COMMAND InkSafetyHonestyTest)

add_executable(TexSvgEngineTest tests/tex_svg_engine_test.cpp)
target_compile_definitions(TexSvgEngineTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(TexSvgEngineTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(TexSvgEngineTest PRIVATE DocumentCore)
add_test(NAME TexSvgEngineTest COMMAND TexSvgEngineTest)

add_executable(SyncClockC23Test tests/sync_clock_c23_test.c)
target_include_directories(SyncClockC23Test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/c_api")
target_link_libraries(SyncClockC23Test PRIVATE DocumentCore)
cu_apply_c23_cpp23(SyncClockC23Test)
add_test(NAME SyncClockC23Test COMMAND SyncClockC23Test)

# Fase 1: Paridad total persona-agente, permisos negativos, MCP round-trip y hilo UI no bloqueante
add_executable(AgentParityCoverageTest tests/agent_parity_coverage_test.cpp)
target_compile_definitions(AgentParityCoverageTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(AgentParityCoverageTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AgentParityCoverageTest PRIVATE CuadernuAppCore CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_test(NAME AgentParityCoverageTest COMMAND AgentParityCoverageTest "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(McpRoundTripTest tests/mcp_round_trip_test.cpp)
target_compile_definitions(McpRoundTripTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(McpRoundTripTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(McpRoundTripTest PRIVATE CuadernuAppCore CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_dependencies(McpRoundTripTest CuadernU)
add_test(NAME McpRoundTripTest COMMAND McpRoundTripTest "${CMAKE_CURRENT_SOURCE_DIR}" "$<TARGET_FILE:CuadernU>")
set_tests_properties(McpRoundTripTest PROPERTIES ENVIRONMENT "MUTATION_MASK=0")

# Órdenes básicas de la ventana real, de punta a punta (Deshacer, Rehacer, Zoom, páginas y papel).
add_executable(WindowCommandsTest tests/window_commands_test.cpp)
target_compile_definitions(WindowCommandsTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(WindowCommandsTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(WindowCommandsTest PRIVATE CuadernuAppCore CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_dependencies(WindowCommandsTest CuadernU)
add_test(NAME WindowCommandsTest COMMAND WindowCommandsTest "$<TARGET_FILE:CuadernU>" "${CMAKE_CURRENT_BINARY_DIR}/prueba_ventana_ordenes")

# Paridad ventana <-> registro: cada orden sin diálogo hace lo mismo en la ventana real y sin ventana.
add_executable(WindowRegistryParityTest tests/window_registry_parity_test.cpp)
target_compile_definitions(WindowRegistryParityTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(WindowRegistryParityTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(WindowRegistryParityTest PRIVATE CuadernuAppCore CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_dependencies(WindowRegistryParityTest CuadernU)
add_test(NAME WindowRegistryParityTest COMMAND WindowRegistryParityTest "$<TARGET_FILE:CuadernU>" "${CMAKE_CURRENT_BINARY_DIR}/prueba_paridad_ventana")
set_tests_properties(WindowRegistryParityTest PROPERTIES TIMEOUT 900)

add_executable(PermissionNegativeTest tests/permission_negative_test.cpp)
target_compile_definitions(PermissionNegativeTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(PermissionNegativeTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(PermissionNegativeTest PRIVATE CuadernuAppCore CuadernuMcp DocumentCore CuadernuTecIntegration tinta_nucleo gdiplus dwmapi)
add_test(NAME PermissionNegativeTest COMMAND PermissionNegativeTest)

add_executable(UiResponsivenessAndJobsTest tests/ui_responsiveness_and_jobs_test.cpp)
target_compile_definitions(UiResponsivenessAndJobsTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(UiResponsivenessAndJobsTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(UiResponsivenessAndJobsTest PRIVATE CuadernuAppCore DocumentCore tinta_nucleo)
add_test(NAME UiResponsivenessAndJobsTest COMMAND UiResponsivenessAndJobsTest)

# Fase 2: .cudoc v2 incremental, unificacion tinta_core, Vitral GPU DirectComposition y SQLite FTS5
# Regla 9 (AGENTS.md): prohibido copiar pdfium.dll desde rutas sueltas de la maquina (p. ej. pypdfium2_raw).
# CuadernU usa Windows.Data.Pdf + lector nativo propio de texto PDF por defecto.

add_executable(CudocV2StorageTest tests/cudoc_v2_storage_test.cpp)
target_compile_definitions(CudocV2StorageTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CudocV2StorageTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CudocV2StorageTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME CudocV2StorageTest COMMAND CudocV2StorageTest)

add_executable(TintaCoreUnificationTest tests/tinta_core_unification_test.cpp)
target_compile_definitions(TintaCoreUnificationTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(TintaCoreUnificationTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(TintaCoreUnificationTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME TintaCoreUnificationTest COMMAND TintaCoreUnificationTest)

add_executable(VitralGpuCompositorTest tests/vitral_gpu_compositor_test.cpp)
target_compile_definitions(VitralGpuCompositorTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(VitralGpuCompositorTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(VitralGpuCompositorTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME VitralGpuCompositorTest COMMAND VitralGpuCompositorTest)

add_executable(PdfiumEngineTest tests/pdfium_engine_test.cpp)
target_compile_definitions(PdfiumEngineTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(PdfiumEngineTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(PdfiumEngineTest PRIVATE DocumentCore tinta_nucleo psapi)
add_test(NAME PdfiumEngineTest COMMAND PdfiumEngineTest)

# Exact text geometry of the own PDF reader: widths, matrices, fonts and word boxes.
add_executable(PdfTextGeometryTest tests/pdf_text_geometry_test.cpp)
target_compile_definitions(PdfTextGeometryTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(PdfTextGeometryTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(PdfTextGeometryTest PRIVATE DocumentCore)
add_test(NAME PdfTextGeometryTest COMMAND PdfTextGeometryTest)

add_executable(GlobalFtsIndexTest tests/global_fts_index_test.cpp)
target_compile_definitions(GlobalFtsIndexTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(GlobalFtsIndexTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(GlobalFtsIndexTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME GlobalFtsIndexTest COMMAND GlobalFtsIndexTest)

# Fase 3: Pizarra/geometria infinita, ingesta academica, YouTube nativo + WSOLA, IA creadora/agente y CRDT/paridad
add_executable(WhiteboardAndGeometryTest tests/whiteboard_and_geometry_test.cpp)
target_compile_definitions(WhiteboardAndGeometryTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(WhiteboardAndGeometryTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(WhiteboardAndGeometryTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME WhiteboardAndGeometryTest COMMAND WhiteboardAndGeometryTest)

add_executable(AcademicIngestionAndEventsTest tests/academic_ingestion_and_events_test.cpp)
target_compile_definitions(AcademicIngestionAndEventsTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(AcademicIngestionAndEventsTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AcademicIngestionAndEventsTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME AcademicIngestionAndEventsTest COMMAND AcademicIngestionAndEventsTest)

add_executable(NativeYoutubeAndWsolaTest tests/native_youtube_and_wsola_test.cpp)
target_compile_definitions(NativeYoutubeAndWsolaTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(NativeYoutubeAndWsolaTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(NativeYoutubeAndWsolaTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME NativeYoutubeAndWsolaTest COMMAND NativeYoutubeAndWsolaTest)

add_executable(AiCanvasAndAgentTest tests/ai_canvas_and_agent_test.cpp)
target_compile_definitions(AiCanvasAndAgentTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(AiCanvasAndAgentTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AiCanvasAndAgentTest PRIVATE CuadernuAppCore DocumentCore CuadernuTecIntegration tinta_nucleo)
add_test(NAME AiCanvasAndAgentTest COMMAND AiCanvasAndAgentTest)

add_executable(CrdtCollabAndParityExtTest tests/crdt_collab_and_parity_ext_test.cpp)
target_compile_definitions(CrdtCollabAndParityExtTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CrdtCollabAndParityExtTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CrdtCollabAndParityExtTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME CrdtCollabAndParityExtTest COMMAND CrdtCollabAndParityExtTest)

# Fase 4 + Fase 4-3D: 4-Casio panel rapido, superpoderes STEM y motor nativo Vitral 3D (14 familias / 88 variantes)
add_executable(CalcQuickPanelAndStemTest tests/calc_quick_panel_and_stem_test.cpp)
target_compile_definitions(CalcQuickPanelAndStemTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(CalcQuickPanelAndStemTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CalcQuickPanelAndStemTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME CalcQuickPanelAndStemTest COMMAND CalcQuickPanelAndStemTest)

add_executable(Vitral3DPhysicsAndPlotsTest tests/vitral_3d_physics_and_plots_test.cpp)
target_compile_definitions(Vitral3DPhysicsAndPlotsTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(Vitral3DPhysicsAndPlotsTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(Vitral3DPhysicsAndPlotsTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME Vitral3DPhysicsAndPlotsTest COMMAND Vitral3DPhysicsAndPlotsTest)

# Fase 5: Prueba de paridad UIA y auditoria de diseño Vitral UI Kit (biblioteca declarada arriba antes de CuadernU)
add_executable(UiaParityAndVitralDesignTest tests/uia_parity_and_vitral_design_test.cpp)
target_compile_definitions(UiaParityAndVitralDesignTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(UiaParityAndVitralDesignTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(UiaParityAndVitralDesignTest PRIVATE CuadernuVitralUi CuadernuAppCore DocumentCore CuadernuTecIntegration tinta_nucleo uiautomationcore)
add_test(NAME UiaParityAndVitralDesignTest COMMAND UiaParityAndVitralDesignTest)

add_executable(ZeroWebViewAndLiveUiaTest
    tests/zero_webview_and_live_uia_test.cpp
    app/studio_tutor_panel.cpp
)
target_compile_definitions(ZeroWebViewAndLiveUiaTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(ZeroWebViewAndLiveUiaTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(ZeroWebViewAndLiveUiaTest PRIVATE CuadernuVitralUi CuadernuAppCore DocumentCore CuadernuTecIntegration tinta_nucleo uiautomationcore gdiplus dwmapi)
add_dependencies(ZeroWebViewAndLiveUiaTest CuadernU)
add_test(NAME ZeroWebViewAndLiveUiaTest COMMAND ZeroWebViewAndLiveUiaTest "$<TARGET_FILE:CuadernU>")

# Fase 6: Puente multiplataforma C ABI FFI para iPadOS/Metal + App Intents
add_library(CuadernuIpadBridge STATIC
    c_api/cuadernu_ipad_bridge.cpp
)
target_compile_definitions(CuadernuIpadBridge PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(CuadernuIpadBridge PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(CuadernuIpadBridge PUBLIC
    CuadernuAppCore
    DocumentCore
    CuadernuTecIntegration
)

add_executable(IpadFfiBridgeTest tests/ipad_ffi_bridge_test.cpp)
target_compile_definitions(IpadFfiBridgeTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN DOC_STUDIO_HAS_ACADEMIC=1)
if(MSVC)
    target_compile_options(IpadFfiBridgeTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(IpadFfiBridgeTest PRIVATE CuadernuIpadBridge CuadernuAppCore DocumentCore CuadernuTecIntegration tinta_nucleo)
add_test(NAME IpadFfiBridgeTest COMMAND IpadFfiBridgeTest "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_executable(MatrixDeepClosureTest tests/matrix_deep_closure_test.cpp)
target_compile_definitions(MatrixDeepClosureTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(MatrixDeepClosureTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(MatrixDeepClosureTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME MatrixDeepClosureTest COMMAND MatrixDeepClosureTest)

add_executable(AirDropWindowsProtocolTest tests/airdrop_windows_protocol_test.cpp)
target_compile_definitions(AirDropWindowsProtocolTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(AirDropWindowsProtocolTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(AirDropWindowsProtocolTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME AirDropWindowsProtocolTest COMMAND AirDropWindowsProtocolTest)

add_executable(MatrixFullParityEngineTest tests/matrix_full_parity_engine_test.cpp)
target_compile_definitions(MatrixFullParityEngineTest PRIVATE _UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(MatrixFullParityEngineTest PRIVATE /W4 /utf-8 /EHsc)
endif()
target_link_libraries(MatrixFullParityEngineTest PRIVATE DocumentCore tinta_nucleo)
add_test(NAME MatrixFullParityEngineTest COMMAND MatrixFullParityEngineTest)





