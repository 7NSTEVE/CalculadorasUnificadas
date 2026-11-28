#include "../app_core/job_system.hpp"
#include "../app_core/session.hpp"
#include "../core/command_stack.hpp"
#include "../core/document_model.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

#ifdef _WIN32
constexpr UINT WM_TEST_PING = WM_APP + 77;
constexpr UINT WM_TEST_JOB_DONE = WM_APP + 78;

struct PingState {
    std::vector<double> latenciesMs;
    std::atomic<int> jobsDone{ 0 };
};

LRESULT CALLBACK TestMsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PingState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_TEST_PING && st) {
        const auto sentUs = static_cast<std::int64_t>(lp);
        const auto nowUs = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        st->latenciesMs.push_back(static_cast<double>(nowUs - sentUs) / 1000.0);
        return 0;
    }
    if (msg == WM_TEST_JOB_DONE && st) {
        st->jobsDone.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
#endif

} // namespace

int main() {
    using namespace CuadernU::Core;
    using namespace DocStudio;

    // 1. UI Thread Responsiveness Test (< 16 ms message latency while 4 heavy background jobs run!)
#ifdef _WIN32
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = TestMsgWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"CuadernuPhase1UiLatencyTestWnd";
        RegisterClassW(&wc);

        PingState ps{};
        HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        Check(hwnd != nullptr, "Created Win32 message-only window for UI latency test");
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ps));

        ServicioTrabajos jobs(2);
        std::vector<std::uint64_t> jobIds;
        for (int k = 0; k < 4; ++k) {
            const auto jid = jobs.Enviar(
                "Simulacion pesada IA/OCR/PDF #" + std::to_string(k), "ia",
                [k](const ContextoEjecucionTrabajo& ctx) -> ResultadoTrabajo {
                    double acc = 0.0;
                    for (int step = 0; step < 20; ++step) {
                        if (ctx.Cancelado()) return { false, true, "Cancelado", "", {} };
                        for (int j = 0; j < 25000; ++j) acc += static_cast<double>((j * (k + 1)) % 97) * 0.0001;
                        ctx.reportarProgreso(static_cast<double>(step + 1) / 20.0, "Procesando...");
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    return { true, false, "Completado", "", { { "checksum", acc } } };
                },
                [hwnd](const InfoTrabajo&) {
                    PostMessageW(hwnd, WM_TEST_JOB_DONE, 0, 0);
                });
            jobIds.push_back(jid);
        }

        // Pump UI messages while continuously posting timed pings
        for (int p = 0; p < 40; ++p) {
            const auto nowUs = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            PostMessageW(hwnd, WM_TEST_PING, static_cast<WPARAM>(p), static_cast<LPARAM>(nowUs));
            MSG m{};
            while (PeekMessageW(&m, hwnd, 0, 0, PM_REMOVE)) {
                DispatchMessageW(&m);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }

        // Wait for all 4 jobs to complete while pumping UI messages
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (ps.jobsDone.load(std::memory_order_relaxed) < 4 && std::chrono::steady_clock::now() < deadline) {
            MSG m{};
            while (PeekMessageW(&m, hwnd, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        Check(ps.jobsDone.load() == 4, "All 4 heavy background jobs delivered completion to UI thread");
        Check(ps.latenciesMs.size() == 40u, "All 40 UI pings measured");
        if (!ps.latenciesMs.empty()) {
            std::sort(ps.latenciesMs.begin(), ps.latenciesMs.end());
            const double p95 = ps.latenciesMs[static_cast<std::size_t>(ps.latenciesMs.size() * 0.95)];
            const double maxMs = ps.latenciesMs.back();
            std::cout << "[INFO] UI message latency under heavy background load: p95=" << p95
                      << " ms, max=" << maxMs << " ms\n";
            Check(p95 < 16.0, "UI thread p95 message latency < 16 ms (got " + std::to_string(p95) + " ms)");
            Check(maxMs < 50.0, "UI thread max message latency < 50 ms (got " + std::to_string(maxMs) + " ms)");
        }

        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
    }
#endif

    // 2. Job cancellation test
    {
        ServicioTrabajos jobs(1);
        const auto jid = jobs.Enviar(
            "Trabajo cancelable largo", "pdf",
            [](const ContextoEjecucionTrabajo& ctx) -> ResultadoTrabajo {
                for (int i = 0; i < 200; ++i) {
                    if (ctx.Cancelado()) return { false, true, "Cancelado por usuario", "", {} };
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                return { true, false, "Termino sin cancelar", "", {} };
            });
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        const auto t0 = std::chrono::steady_clock::now();
        Check(jobs.Cancelar(jid), "Cancelar() returned true for active job");
        Check(jobs.Esperar(jid, 3000), "Cancelled job exited cleanly");
        const auto cancelMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        const auto info = jobs.ObtenerEstado(jid);
        Check(info.has_value() && info->estado == EstadoTrabajo::Cancelado, "Job state recorded as Cancelado");
        Check(cancelMs < 500, "Job cancelled rapidly (< 500 ms, got " + std::to_string(cancelMs) + " ms)");
    }

    // 3. Unlimited Undo (> 500 steps, surpassing old 256 cap!) + Undo boundary + Transactions
    {
        DocumentModel doc;
        CommandStack stack{ 0 }; // 0 = unlimited
        Check(stack.MaxDepth() == 0u, "Default Phase 1 CommandStack maxDepth is 0 (unlimited)");

        const ObjectTarget tgt{ false, 0 };
        constexpr int kSteps = 600;
        for (int i = 0; i < kSteps; ++i) {
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            tb.layerId = doc.ActiveLayerId();
            tb.bounds = { 20.0 + (i % 20) * 10.0, 20.0 + (i / 20) * 10.0, 80.0, 20.0 };
            tb.textUtf8 = "Paso #" + std::to_string(i);
            Check(stack.Execute(doc, std::make_unique<AddObjectCommand>(tgt, std::move(tb))), "Execute step");
        }
        Check(stack.UndoCount() == static_cast<std::size_t>(kSteps), "Unlimited Undo retained all 600 steps (> 256 old cap)");
        Check(doc.Pages()[0].objects.size() == static_cast<std::size_t>(kSteps), "All 600 objects present");

        for (int i = 0; i < kSteps; ++i) Check(stack.Undo(doc), "Undo step");
        Check(doc.Pages()[0].objects.empty(), "All 600 steps cleanly undone");
        for (int i = 0; i < kSteps; ++i) Check(stack.Redo(doc), "Redo step");
        Check(doc.Pages()[0].objects.size() == static_cast<std::size_t>(kSteps), "All 600 steps cleanly redone");

        // Undo boundary protection
        stack.SetUndoBoundary();
        Check(!stack.CanUndo(), "Undo boundary blocks undoing past loaded baseline");

        // Atomic transaction grouping (5 edits -> 1 single Undo!)
        stack.BeginTransaction("Grupo de 5 notas");
        Check(stack.IsInTransaction(), "In transaction");
        for (int i = 0; i < 5; ++i) {
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            tb.layerId = doc.ActiveLayerId();
            tb.bounds = { 50.0, 50.0 + i * 20.0, 100.0, 18.0 };
            tb.textUtf8 = "Tx " + std::to_string(i);
            stack.Execute(doc, std::make_unique<AddObjectCommand>(tgt, std::move(tb)));
        }
        Check(stack.CommitTransaction(doc), "Commit transaction succeeds");
        Check(doc.Pages()[0].objects.size() == static_cast<std::size_t>(kSteps + 5), "5 transaction objects added");
        Check(stack.UndoCount() == 1u, "5 transaction commands collapsed into 1 single Undo step");
        Check(stack.Undo(doc), "Single Undo reverts all 5 transaction objects");
        Check(doc.Pages()[0].objects.size() == static_cast<std::size_t>(kSteps), "All 5 transaction objects removed atomically");

        // Transaction rollback
        stack.BeginTransaction("Transaccion abortada");
        AnnotationObject doomed{};
        doomed.kind = ObjectKind::TextBox;
        doomed.layerId = doc.ActiveLayerId();
        doomed.bounds = { 10.0, 10.0, 60.0, 20.0 };
        doomed.textUtf8 = "Abortado";
        stack.Execute(doc, std::make_unique<AddObjectCommand>(tgt, std::move(doomed)));
        Check(stack.RollbackTransaction(doc), "Rollback transaction succeeds");
        Check(doc.Pages()[0].objects.size() == static_cast<std::size_t>(kSteps), "Rolled back object cleanly removed");
    }

    // 4. Reversible Phase 1 commands: Layers, DuplicatePage, HTR, DocumentMetadata
    {
        DocumentModel doc;
        CommandStack stack{ 0 };
        const ObjectTarget tgt{ false, 0 };

        // AddLayer -> ModifyLayer -> MoveLayer -> SetActiveLayer -> RemoveLayer -> Undo all -> Redo all
        const std::size_t baseLayers = doc.Layers().size();
        auto addLayer = std::make_unique<AddLayerCommand>("Capa A", true, false, true, 0.8, true);
        const std::uint64_t lidA = addLayer->LayerId();
        (void)lidA;
        const AddLayerCommand* rawAdd = addLayer.get();
        Check(stack.Execute(doc, std::move(addLayer)), "AddLayerCommand executes");
        const std::uint64_t newLid = rawAdd->LayerId();
        Check(doc.Layers().size() == baseLayers + 1u && doc.ActiveLayerId() == newLid, "Layer added and activated");

        LayerModel modL = *doc.FindLayer(newLid);
        modL.visible = false;
        modL.locked = true;
        modL.opacity = 0.4;
        Check(stack.Execute(doc, std::make_unique<ModifyLayerPropertiesCommand>(newLid, modL)), "ModifyLayerPropertiesCommand executes");
        Check(!doc.IsLayerVisible(newLid) && doc.IsLayerLocked(newLid), "Layer visibility/lock mutated");

        Check(stack.Execute(doc, std::make_unique<MoveLayerCommand>(doc.Layers().size() - 1u, 0u)), "MoveLayerCommand executes");
        Check(doc.Layers().front().id == newLid, "Layer moved to index 0");

        Check(stack.Execute(doc, std::make_unique<RemoveLayerCommand>(newLid)), "RemoveLayerCommand executes");
        Check(doc.Layers().size() == baseLayers, "Layer removed");

        Check(stack.Undo(doc) && doc.Layers().size() == baseLayers + 1u, "Undo RemoveLayer restores layer");
        Check(stack.Undo(doc) && doc.Layers().back().id == newLid, "Undo MoveLayer restores order");
        Check(stack.Undo(doc) && doc.IsLayerVisible(newLid) && !doc.IsLayerLocked(newLid), "Undo ModifyLayer restores properties");
        Check(stack.Undo(doc) && doc.Layers().size() == baseLayers, "Undo AddLayer removes layer cleanly");

        // DuplicatePageCommand
        AnnotationObject stroke{};
        stroke.kind = ObjectKind::InkStroke;
        stroke.layerId = doc.ActiveLayerId();
        stroke.inkPoints = { { 10, 10, 0.7f, 0, 0, 0 }, { 80, 40, 0.7f, 0, 0, 16 } };
        stroke.RecomputeBounds();
        auto addSt = std::make_unique<AddObjectCommand>(tgt, std::move(stroke));
        const std::uint64_t strokeId = addSt->ObjectId();
        (void)strokeId;
        const AddObjectCommand* rawSt = addSt.get();
        Check(stack.Execute(doc, std::move(addSt)), "Add stroke for HTR & duplicate test");
        const std::uint64_t actualStrokeId = rawSt->ObjectId();

        Check(stack.Execute(doc, std::make_unique<SetHtrTextCommand>(tgt, actualStrokeId, "F = m * a")), "SetHtrTextCommand executes");
        Check(doc.Pages()[0].objects.back().htrRecognizedTextUtf8 == "F = m * a", "HTR text applied");
        Check(stack.Undo(doc) && doc.Pages()[0].objects.back().htrRecognizedTextUtf8.empty(), "Undo SetHtrText clears HTR");
        Check(stack.Redo(doc) && doc.Pages()[0].objects.back().htrRecognizedTextUtf8 == "F = m * a", "Redo SetHtrText restores HTR");

        Check(stack.Execute(doc, std::make_unique<DuplicatePageCommand>(0)), "DuplicatePageCommand executes");
        Check(doc.Pages().size() == 2u && doc.Pages()[1].objects.size() == 1u, "Duplicated page preserves objects");
        Check(stack.Undo(doc) && doc.Pages().size() == 1u, "Undo DuplicatePage removes clone");

        // SetDocumentMetadataCommand
        const std::string oldTitle = doc.Title();
        Check(stack.Execute(doc, std::make_unique<SetDocumentMetadataCommand>("Fisica III - Ondas", DocumentMode::InfiniteCanvas, true)),
              "SetDocumentMetadataCommand executes");
        Check(doc.Title() == "Fisica III - Ondas" && doc.Mode() == DocumentMode::InfiniteCanvas && doc.DoublePageSpread(),
              "Document metadata updated");
        Check(stack.Undo(doc) && doc.Title() == oldTitle && doc.Mode() == DocumentMode::PaginatedPdf && !doc.DoublePageSpread(),
              "Undo SetDocumentMetadata restores original metadata");
    }

    // 5. Debounced draft autosave (zero periodic timer while idle!)
    {
        SesionDocumento ses;
        ses.autosaveDebounceMs = 3000;
        Check(!ses.DebeGuardarBorrador(10000), "Idle session requires no draft autosave");
        ses.MarcarEdicion(1000);
        Check(!ses.DebeGuardarBorrador(2500), "Autosave waits during debounce window (1500 ms < 3000 ms)");
        Check(ses.DebeGuardarBorrador(4500), "Autosave triggers once debounce elapsed (3500 ms >= 3000 ms)");

        const fs::path draftDir = fs::temp_directory_path() / "cuadernu_phase1_draft_test";
        std::error_code ec;
        fs::remove_all(draftDir, ec);
        std::string err;
        ses.lastEditSteadyMs = (SesionDocumento::NowSteadyMs() > 5000) ? (SesionDocumento::NowSteadyMs() - 5000) : 0;
        Check(ses.GuardarBorradorSiPendiente(draftDir.wstring(), &err), "GuardarBorradorSiPendiente writes recovery draft: " + err);
        Check(!ses.sessionDraftPath.empty() && fs::exists(fs::path(ses.sessionDraftPath)), "Recovery draft .cudoc exists on disk");
        Check(!ses.draftDirtyPending, "Pending dirty flag cleared after draft write");
        ses.DescartarBorrador();
        Check(!fs::exists(draftDir / "draft.cudoc"), "DescartarBorrador removes draft file");
        fs::remove_all(draftDir, ec);
    }

    if (g_failures == 0) {
        std::cout << "[PASS] UiResponsivenessAndJobsTest: UI thread non-blocking (<16ms p95), job cancellation, 600-step unlimited Undo, atomic transactions, reversible layers/HTR/pages, and debounced autosave all passed.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] UiResponsivenessAndJobsTest FAILED with " << g_failures << " failure(s).\n";
    return 1;
}
