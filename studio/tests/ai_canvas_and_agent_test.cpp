#include "../core/ai_canvas_agent.hpp"

#include <chrono>
#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;
using namespace DocStudio::AiCanvas;
using namespace CuadernU::Core;
using json = nlohmann::json;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    // 1. 20-tool provider schemas across Gemini, OpenAI, Anthropic, Ollama
    {
        for (auto fmt : { AiToolProviderFormat::Gemini, AiToolProviderFormat::OpenAI, AiToolProviderFormat::Anthropic, AiToolProviderFormat::Ollama }) {
            const json schema = AiCanvasCreator::BuildProviderToolSchemas(fmt);
            Check(schema.is_array() && schema.size() == 20u, "Provider tool schema has all 20 canvas creation tools");
        }
    }

    // 2. 3.8-bis: 60-request Spanish corpus + strict validation + EngineeringCas gate + single Ctrl+Z undo
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        CommandStack stack{ 0 };

        AiCanvasCreator creator;
        creator.SetProvenance("google_gemini", "gemini-2.5-pro");

        std::size_t validAccepted = 0;
        // 50 valid Spanish canvas creation requests across text, formulas, shapes, ink, tables, 3D, circuits
        for (std::size_t i = 0; i < 50u; ++i) {
            StageValidationResult r{};
            const double y = 60.0 + static_cast<double>(i % 10) * 65.0;
            switch (i % 5) {
            case 0:
                r = creator.StageToolCall(doc, 0, "escribir_texto", { { "texto", "Teorema #" + std::to_string(i) }, { "x", 70.0 }, { "y", y }, { "w", 240.0 }, { "h", 50.0 } });
                break;
            case 1:
                r = creator.StageToolCall(doc, 0, "insertar_ecuacion", { { "expresion", "2 + 3 * 4" }, { "resultado_ia", 14.0 }, { "x", 70.0 }, { "y", y } });
                break;
            case 2:
                r = creator.StageToolCall(doc, 0, "dibujar_figuras", { { "figura", "rectangulo" }, { "x", 70.0 }, { "y", y }, { "w", 140.0 }, { "h", 60.0 } });
                break;
            case 3:
                r = creator.StageToolCall(doc, 0, "dibujar_trazos", { { "puntos", json::array({ { 60.0, y }, { 140.0, y + 12.0 }, { 210.0, y } }) } });
                break;
            case 4:
                r = creator.StageToolCall(doc, 0, "insertar_tabla", { { "filas", json::array({ json::array({ "Magnitud", "SI" }), json::array({ "Fuerza", "N" }) }) }, { "x", 70.0 }, { "y", y } });
                break;
            }
            if (r.accepted) ++validAccepted;
        }
        Check(validAccepted == 50u, "50/50 valid Spanish AI creation requests staged cleanly (" + std::to_string(validAccepted) + "/50)");

        // 10 negative / invalid / CAS-discrepancy requests (100% MUST be rejected!)
        std::size_t invalidRejected = 0;
        // Wrong numerical math claim: CAS must catch 2 + 2 != 5!
        const auto casWrong = creator.StageToolCall(doc, 0, "insertar_ecuacion", { { "expresion", "2 + 2" }, { "resultado_ia", 5.0 } });
        if (!casWrong.accepted && casWrong.casBlocked) ++invalidRejected;
        Check(!casWrong.accepted && casWrong.casBlocked, "EngineeringCas blocked erroneous AI math claim (2+2=5)");

        // Unknown tool
        if (!creator.StageToolCall(doc, 0, "herramienta_inventada", {}).accepted) ++invalidRejected;
        // Empty text
        if (!creator.StageToolCall(doc, 0, "escribir_texto", { { "texto", "" } }).accepted) ++invalidRejected;
        // Negative size bounds
        if (!creator.StageToolCall(doc, 0, "dibujar_figuras", { { "figura", "rectangulo" }, { "w", -20.0 }, { "h", 50.0 } }).accepted) ++invalidRejected;
        // Stroke with < 2 points
        if (!creator.StageToolCall(doc, 0, "dibujar_trazos", { { "puntos", json::array({ { 10, 10 } }) } }).accepted) ++invalidRejected;
        // Stroke exceeding 2000-point DoS quota
        {
            json hugePts = json::array();
            for (int k = 0; k < 2100; ++k) hugePts.push_back(json::array({ k, k }));
            if (!creator.StageToolCall(doc, 0, "dibujar_trazos", { { "puntos", hugePts } }).accepted) ++invalidRejected;
        }
        // Empty formula
        if (!creator.StageToolCall(doc, 0, "insertar_ecuacion", { { "expresion", "" } }).accepted) ++invalidRejected;
        // Empty 3D model
        if (!creator.StageToolCall(doc, 0, "insertar_objeto_3d", { { "modelo", "" } }).accepted) ++invalidRejected;
        // Wrong CAS algebra claim
        if (!creator.StageToolCall(doc, 0, "insertar_ecuacion", { { "expresion", "10 * 5" }, { "resultado_ia", 99.0 } }).accepted) ++invalidRejected;
        // Invalid page index
        if (!creator.StageToolCall(doc, 99, "escribir_texto", { { "texto", "hola" } }).accepted) ++invalidRejected;

        Check(invalidRejected == 10u, "10/10 invalid & CAS-erroneous payloads rejected (" + std::to_string(invalidRejected) + "/10)");

        // Atomic accept + SINGLE Ctrl+Z reverts all 50 staged objects cleanly!
        std::string err;
        Check(creator.AcceptAllAtomic(doc, stack, { false, 0 }, &err), "AcceptAllAtomic committed 50 objects: " + err);
        Check(doc.Pages()[0].objects.size() == 50u, "50 AI objects present on page");
        Check(stack.Undo(doc), "Single Undo executed");
        Check(doc.Pages()[0].objects.empty(), "Single Ctrl+Z reverted ALL 50 AI objects cleanly");
    }

    // 3. 3.8-ter: 30-task multi-step Autonomous Notebook Agent over Phase 1 PuenteParidadAgente
    {
        std::size_t tasksPassed = 0;
        for (int t = 0; t < 30; ++t) {
            PuenteParidadAgente bridge;
            AutonomousNotebookAgent agent(bridge);
            const std::uint32_t safeScopes = MaskOf(AmbitoPermiso::Leer) | MaskOf(AmbitoPermiso::EditarContenido);
            agent.Configure("Gemini", AgentAutonomyLevel::Live, { 5, 10000, 8000 }, safeScopes);

            const auto rep = agent.RunTask("Resolver ejercicio " + std::to_string(t), [&](const json&, std::size_t step, const auto&) {
                AgentPlannedStep s{};
                if (step == 0) {
                    s.thoughtUtf8 = "Escribir enunciado";
                    s.operationUtf8 = "comando.ejecutar";
                    s.commandOrKeyIdUtf8 = "objeto.agregar_texto";
                    s.params = { { "texto", "Paso 1 ejercicio " + std::to_string(t) } };
                    s.cursorTarget = { 90.0, 90.0 };
                } else {
                    s.thoughtUtf8 = "Trazar diagrama";
                    s.operationUtf8 = "comando.ejecutar";
                    s.commandOrKeyIdUtf8 = "tinta.trazar";
                    s.params = { { "puntos", json::array({ { 60, 140 }, { 180, 140 } }) } };
                    s.cursorTarget = { 120.0, 140.0 };
                    s.isFinal = true;
                }
                return s;
            });
            if (rep.completed && rep.stepsExecuted == 2u && bridge.Sesion().doc.Pages()[0].objects.size() == 2u) {
                ++tasksPassed;
            }
        }
        Check(tasksPassed == 30u, "30/30 multi-step autonomous notebook tasks passed (" + std::to_string(tasksPassed) + "/30)");

        // Security scope gate + user-pen coexistence + surgical agent-only revert + Stop < 200 ms
        PuenteParidadAgente bridge;
        // User draws a personal stroke FIRST
        const auto userCtxActor = IdentidadAgente::UsuarioLocal(true);
        ContextoComando userCtx{ bridge.Sesion(), &bridge.Ajustes(), userCtxActor };
        const auto userRes = bridge.Comandos().Ejecutar("tinta.trazar", userCtx, {
            { "puntos", json::array({ { 10, 10 }, { 40, 20 } }) }
        });
        Check(userRes.ok, "User personal stroke added");
        const std::uint64_t userStrokeId = userRes.datos.value("object_id", std::uint64_t{ 0 });

        AutonomousNotebookAgent agent(bridge);
        const std::uint32_t editOnlyScope = MaskOf(AmbitoPermiso::Leer) | MaskOf(AmbitoPermiso::EditarContenido);
        agent.Configure("Gemini", AgentAutonomyLevel::Live, { 5, 10000, 8000 }, editOnlyScope);

        const auto repScope = agent.RunTask("Probar permiso prohibido + escritura valida", [&](const json&, std::size_t step, const auto&) {
            AgentPlannedStep s{};
            if (step == 0) {
                s.thoughtUtf8 = "Intentar operacion fuera de alcance (CuentaYSeguridad)";
                s.operationUtf8 = "comando.ejecutar";
                s.commandOrKeyIdUtf8 = "seguridad.guardar_cifrado";
                s.params = { { "contrasena", "abc" } };
            } else {
                s.thoughtUtf8 = "Escribir nota permitida";
                s.operationUtf8 = "comando.ejecutar";
                s.commandOrKeyIdUtf8 = "objeto.agregar_texto";
                s.params = { { "texto", "Nota creada por el agente" } };
                s.isFinal = true;
            }
            return s;
        });
        Check(repScope.scopeRejections == 1u, "Out-of-scope security command rejected by agent guard");
        Check(bridge.Sesion().doc.Pages()[0].objects.size() == 2u, "User stroke + agent note both present");

        // Surgical revert removes ONLY agent objects and keeps user stroke untouched!
        const std::size_t reverted = agent.RevertAllAgentActions();
        Check(reverted == 1u && bridge.Sesion().doc.Pages()[0].objects.size() == 1u &&
              bridge.Sesion().doc.Pages()[0].objects[0].id == userStrokeId,
              "RevertAllAgentActions removed only agent note while preserving user stroke 100%");

        // Instant stop latency < 200 ms + Tutor mode pause
        agent.Configure("Gemini", AgentAutonomyLevel::Tutor, { 5, 10000, 8000 }, editOnlyScope);
        const auto repTutor = agent.RunTask("Modo Tutor", [&](const json&, std::size_t, const auto&) {
            AgentPlannedStep s{};
            s.thoughtUtf8 = "Dar pista socratica";
            s.operationUtf8 = "comando.ejecutar";
            s.commandOrKeyIdUtf8 = "objeto.agregar_texto";
            s.params = { { "texto", "Pista: recuerda la ley de Ohm V = I*R" } };
            s.askUserQuestion = true;
            s.tutorQuestionUtf8 = "Cual es la corriente si V = 12 V y R = 4 Ohm?";
            return s;
        });
        Check(repTutor.pausedForStepOrTutor && !repTutor.tutorPromptUtf8.empty(), "Tutor mode paused cleanly with Socratic question");

        agent.Configure("Gemini", AgentAutonomyLevel::Live, { 50, 10000, 8000 }, editOnlyScope);
        const auto repStop = agent.RunTask("Stop test", [&](const json&, std::size_t, const auto&) {
            // Simulate user pressing instant Stop button while agent is running
            agent.RequestStop();
            AgentPlannedStep s{};
            s.operationUtf8 = "comando.ejecutar";
            s.commandOrKeyIdUtf8 = "objeto.agregar_texto";
            s.params = { { "texto", "No debe ejecutarse" } };
            return s;
        });
        Check(repStop.stoppedByUser && repStop.stepsExecuted == 0u && repStop.stopLatencyMs < 200.0,
              "Instant RequestStop halted agent in " + std::to_string(repStop.stopLatencyMs) + " ms (< 200 ms)");

        // 4. Live Vault LLM planner fail-closed & strict JSON step parsing (positive + negative)
        AiProviderVault emptyVault;
        std::string cfgErr;
        auto unconfiguredPlanner = CreateVaultLlmPlanner(emptyVault, &cfgErr);
        Check(!unconfiguredPlanner && !cfgErr.empty(),
              "CreateVaultLlmPlanner fails closed honestly when no API key/provider is configured");

        AgentPlannedStep parsedStep{};
        std::string parseErr;
        const std::string fencedReply =
            "```json\n"
            "{\"thought\":\"Escribir ecuacion\",\"operation\":\"comando.ejecutar\","
            "\"id\":\"objeto.agregar_texto\",\"params\":{\"texto\":\"F = m*a\"},\"final\":true}\n"
            "```";
        Check(ParseVaultLlmStepJson(fencedReply, parsedStep, &parseErr) &&
              parsedStep.operationUtf8 == "comando.ejecutar" &&
              parsedStep.commandOrKeyIdUtf8 == "objeto.agregar_texto" &&
              parsedStep.isFinal,
              "ParseVaultLlmStepJson parses fenced valid JSON plan step: " + parseErr);

        AgentPlannedStep badStep{};
        Check(!ParseVaultLlmStepJson("Lo siento, no puedo ayudarte en texto plano.", badStep, &parseErr),
              "ParseVaultLlmStepJson rejects non-JSON plain text cleanly");
        Check(!ParseVaultLlmStepJson(R"({"thought":"sin id","operation":"comando.ejecutar"})", badStep, &parseErr),
              "ParseVaultLlmStepJson rejects missing command id cleanly");
    }

    if (g_failures == 0) {
        std::cout << "[PASS] AiCanvasAndAgentTest: all 3.8-bis & 3.8-ter gates verified (60 + 30 corpus).\n";
        return 0;
    }
    std::cerr << "[SUMMARY] AiCanvasAndAgentTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
