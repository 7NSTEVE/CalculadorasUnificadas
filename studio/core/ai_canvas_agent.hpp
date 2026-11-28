#pragma once

#include "../app_core/agent_parity_bridge.hpp"
#include "ai_provider_vault.hpp"
#include "doc_types.hpp"
#include "document_model.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace DocStudio::AiCanvas {

// ============================================================================
// 1. 3.8-bis: AI Canvas Content Creation + Suggestion Layer + CAS Gate
// ============================================================================

enum class AiToolProviderFormat : std::uint8_t {
    Gemini = 0,
    OpenAI = 1,
    Anthropic = 2,
    Ollama = 3
};

struct StagedAiOperation {
    std::string toolNameUtf8;
    nlohmann::json arguments;
    AnnotationObject previewObject{};
    bool hasPreviewObject = false;
    bool casVerified = false;
    bool casDiscrepancyDetected = false;
    std::string casDiagnosticUtf8;
    std::string provenanceProviderUtf8;
    std::string provenanceModelUtf8;
};

struct StageValidationResult {
    bool accepted = false;
    bool casBlocked = false;
    std::string errorOrWarningUtf8;
};

class AiCanvasCreator {
public:
    static constexpr std::size_t kMaxObjectsPerBatch = 64u;
    static constexpr std::size_t kMaxPointsPerStroke = 2000u;

    // Builds the canonical 20-tool schema catalog for Gemini, OpenAI, Anthropic, or Ollama
    static nlohmann::json BuildProviderToolSchemas(AiToolProviderFormat fmt);

    void SetProvenance(std::string providerUtf8, std::string modelUtf8) {
        providerUtf8_ = std::move(providerUtf8);
        modelUtf8_ = std::move(modelUtf8);
    }

    // Strictly validates schema, bounds, object limits, AND runs EngineeringCas verification on
    // any math formula/result before staging into the transparent "Sugerencia" layer.
    StageValidationResult StageToolCall(
        const DocumentModel& doc,
        std::size_t targetPageIndex,
        const std::string& toolNameUtf8,
        const nlohmann::json& args);

    const std::vector<StagedAiOperation>& StagedOperations() const noexcept { return staged_; }
    std::size_t StagedCount() const noexcept { return staged_.size(); }

    // Commits ALL staged suggestion objects into `doc` as ONE single Undo transaction!
    // Pressing Ctrl+Z once reverts the entire AI batch cleanly.
    bool AcceptAllAtomic(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        std::string* outErr = nullptr);

    void RejectAll() noexcept { staged_.clear(); }
    const std::vector<std::uint64_t>& LastCommittedObjectIds() const noexcept { return lastCommittedObjectIds_; }

private:
    std::string providerUtf8_ = "google_gemini";
    std::string modelUtf8_ = "gemini-2.5-pro";
    std::vector<StagedAiOperation> staged_;
    std::vector<std::uint64_t> lastCommittedObjectIds_;
};

// ============================================================================
// 2. 3.8-ter: Autonomous Agent Mode ("Uses the notebook like a human")
// ============================================================================

enum class AgentAutonomyLevel : std::uint8_t {
    Suggest = 0,    // Stages everything in Suggestion Layer until approved
    StepByStep = 1, // Pauses after every single step waiting for user "Seguir"
    Live = 2,       // Executes autonomously on scoped notebook with live collaborator cursor
    Tutor = 3       // Writes one step, asks user question, waits for answer & verifies with CAS
};

struct AgentPresenceCursor {
    bool visible = false;
    double x = 0.0;
    double y = 0.0;
    std::string activeToolUtf8 = "pluma";
    std::string colorHexUtf8 = "#1A73E8FF";
    std::string agentNameUtf8 = "Gemini";
};

struct AgentBudget {
    std::size_t maxSteps = 20;
    std::uint64_t maxDurationMs = 30000;
    std::size_t maxTokens = 32000;
};

struct AgentPlannedStep {
    std::string thoughtUtf8;
    std::string operationUtf8; // "comando.ejecutar", "ajuste.escribir", "interfaz.activar", ...
    std::string commandOrKeyIdUtf8;
    nlohmann::json params = nlohmann::json::object();
    DocPoint cursorTarget{ 120.0, 120.0 };
    bool isFinal = false;
    bool askUserQuestion = false;
    std::string tutorQuestionUtf8;
};

struct AgentAuditEntry {
    std::size_t stepNumber = 0;
    std::string thoughtUtf8;
    std::string actionSummaryUtf8;
    bool ok = false;
    bool blockedByScope = false;
    std::string diagnosticUtf8;
};

struct AgentRunReport {
    bool completed = false;
    bool stoppedByUser = false;
    bool pausedForStepOrTutor = false;
    bool hitBudgetLimit = false;
    std::size_t stepsExecuted = 0;
    std::size_t scopeRejections = 0;
    double stopLatencyMs = 0.0;
    std::string tutorPromptUtf8;
    std::vector<AgentAuditEntry> auditTrail;
};

using AgentPlannerCallback = std::function<AgentPlannedStep(
    const nlohmann::json& observationJson,
    std::size_t stepIndex,
    const std::vector<AgentAuditEntry>& history)>;

class AutonomousNotebookAgent {
public:
    explicit AutonomousNotebookAgent(CuadernU::Core::PuenteParidadAgente& bridge);

    void Configure(
        std::string agentNameUtf8,
        AgentAutonomyLevel level,
        AgentBudget budget,
        std::uint32_t allowedScopeMask);

    // Executes the Observe -> Think -> Act -> Verify loop exclusively via Phase 1's PuenteParidadAgente.
    AgentRunReport RunTask(
        const std::string& goalPromptUtf8,
        const AgentPlannerCallback& planner);

    // Stops the agent immediately (< 200 ms) without leaving partial strokes or corrupted objects.
    void RequestStop() noexcept { stopRequested_.store(true, std::memory_order_release); }
    bool IsStopRequested() const noexcept { return stopRequested_.load(std::memory_order_acquire); }

    // Coexistence with user pen: if user draws near the agent cursor, agent yields without losing user strokes.
    void NotifyUserStrokeInZone(const DocRect& userStrokeBounds);

    // Reverts ONLY the objects/changes created by the agent during its session, leaving any
    // concurrent user strokes untouched!
    std::size_t RevertAllAgentActions();

    const AgentPresenceCursor& Presence() const noexcept { return presence_; }
    const std::vector<std::uint64_t>& AgentCreatedObjectIds() const noexcept { return agentCreatedObjectIds_; }

private:
    CuadernU::Core::PuenteParidadAgente& bridge_;
    std::string agentNameUtf8_ = "Gemini";
    AgentAutonomyLevel level_ = AgentAutonomyLevel::Live;
    AgentBudget budget_{};
    std::uint32_t allowedScopes_ =
        CuadernU::Core::MaskOf(CuadernU::Core::AmbitoPermiso::Leer) |
        CuadernU::Core::MaskOf(CuadernU::Core::AmbitoPermiso::EditarContenido);
    AgentPresenceCursor presence_{};
    std::atomic<bool> stopRequested_{ false };
    bool yieldedToUser_ = false;
    std::vector<std::uint64_t> agentCreatedObjectIds_;
    std::vector<std::pair<ObjectTarget, std::uint64_t>> agentCreatedTargets_;

    bool IsCommandAllowedByAgentScope(const std::string& cmdId, std::string& outReason) const;
};

// Strictly parses an LLM JSON tool-plan step (rejects malformed output without touching the page).
bool ParseVaultLlmStepJson(
    const std::string& rawReplyUtf8,
    AgentPlannedStep& outStep,
    std::string* outErr = nullptr);

// Creates a live WinHTTP LLM planner backed by the user's configured AiProviderVault (Gemini/OpenAI/Anthropic/Ollama).
// Fails closed (returns nullptr + honest error) when no cloud key or local model is configured.
AgentPlannerCallback CreateVaultLlmPlanner(
    const AiProviderVault& vault,
    std::string* outConfigErr = nullptr);

} // namespace DocStudio::AiCanvas
