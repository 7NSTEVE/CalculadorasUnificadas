#pragma once

#include "../circuit/mna_solver.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"
#include "../integrations/academic_ingestion/ingestion_center.hpp"
#include "engineering_cas.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio::StemSuperpowers {

// ============================================================================
// 4.3 Dimensional Engineering Units Engine (SI Base Exponents M, L, T, I, Th, N, J)
//     Blocks incompatible additions (e.g. "1 N*m + 1 m") & converts via "|"
// ============================================================================

struct SiDimension {
    int mass = 0;        // kg (M)
    int length = 0;      // m  (L)
    int time = 0;        // s  (T)
    int current = 0;     // A  (I)
    int temp = 0;        // K  (Theta)
    int amount = 0;      // mol (N)
    int luminous = 0;    // cd (J)

    bool operator==(const SiDimension& o) const noexcept {
        return mass == o.mass && length == o.length && time == o.time &&
               current == o.current && temp == o.temp && amount == o.amount && luminous == o.luminous;
    }
    bool operator!=(const SiDimension& o) const noexcept { return !(*this == o); }
    SiDimension operator+(const SiDimension& o) const noexcept {
        return { mass + o.mass, length + o.length, time + o.time, current + o.current,
                 temp + o.temp, amount + o.amount, luminous + o.luminous };
    }
    SiDimension operator-(const SiDimension& o) const noexcept {
        return { mass - o.mass, length - o.length, time - o.time, current - o.current,
                 temp - o.temp, amount - o.amount, luminous - o.luminous };
    }
    SiDimension Scale(int p) const noexcept {
        return { mass * p, length * p, time * p, current * p, temp * p, amount * p, luminous * p };
    }
    bool IsDimensionless() const noexcept {
        return mass == 0 && length == 0 && time == 0 && current == 0 && temp == 0 && amount == 0 && luminous == 0;
    }
};

struct DimensionalQuantity {
    bool ok = false;
    bool dimensionMismatch = false;
    double valueInSi = 0.0;
    double convertedValue = 0.0;
    SiDimension dim{};
    std::string targetUnitUtf8;
    std::string diagnosticUtf8;
};

class DimensionalUnitEngine {
public:
    // Evaluates engineering unit expressions supporting +, -, *, /, ^, and "|" conversion
    // Examples:
    //   "120 km/h | m/s" -> 33.3333 m/s
    //   "10 N * 5 m | J" -> 50 J
    //   "1 N*m + 1 m"    -> ok=false, dimensionMismatch=true!
    static DimensionalQuantity EvaluateDimensionalExpression(const std::string& exprUtf8);
    static bool LookupUnit(const std::string& unitToken, double& outScaleToSi, SiDimension& outDim);
};

// ============================================================================
// 4.4 CheckMyWork Step-by-Step Pedagogical Auditor (Zero False Pass)
// ============================================================================

struct StepAuditItem {
    std::size_t stepIndex = 0;
    bool valid = true;
    std::string errorCategoryUtf8; // "", "sign_error", "arithmetic_error", "dimension_error", "invalid_algebra"
    std::string hintUtf8;
};

struct CheckMyWorkReport {
    bool allStepsValid = true;
    std::size_t firstErrorStepIndex = 0;
    std::vector<StepAuditItem> items;
};

class CheckMyWorkAuditor {
public:
    // Verifies sequential derivation steps ("step_0", "step_1", ...) numerically & dimensionally
    // using randomized substitution points when symbolic variables are present.
    static CheckMyWorkReport AuditDerivationSteps(
        const std::vector<std::string>& stepsUtf8,
        const Cas::SymbolEnv& env = {});
};

// ============================================================================
// 4.5 Engineering Circuit Lab (Virtual Multimeter + Transient Oscilloscope)
// ============================================================================

struct MultimeterReading {
    bool ok = false;
    std::vector<std::pair<int, double>> nodeVoltagesV;
    double totalPowerW = 0.0;
    std::string summaryUtf8;
};

struct OscilloscopeTrace {
    bool ok = false;
    std::vector<double> timeSec;
    std::vector<double> voltageV;
    double peakVoltageV = 0.0;
    double steadyStateVoltageV = 0.0;
};

class EngineeringCircuitLab {
public:
    // Solves a DC resistive network netlist via real MNA solver & returns node multimeter readings
    static MultimeterReading MeasureDcNetlist(const std::string& netlistUtf8);

    // Simulates first-order RC step charging response vC(t) = Vs * (1 - exp(-t / (R*C))) via
    // trapezoidal integration so virtual oscilloscope traces match analytical reference within < 1%!
    static OscilloscopeTrace SimulateRcStepOscilloscope(
        double vSourceV,
        double resistanceOhm,
        double capacitanceF,
        double durationSec,
        std::size_t samples = 200);
};

// ============================================================================
// 4.2 Reactive Canvas Propagator (< 50 ms) & 4.10 Focus "Hoy" Dashboard
// ============================================================================

struct ReactivePropagationStats {
    std::size_t variablesLoaded = 0;
    std::size_t blocksRecomputed = 0;
    double elapsedMs = 0.0;
};

ReactivePropagationStats PropagateReactiveVariablesOnPage(
    DocumentModel& doc,
    std::size_t pageIndex0);

struct TodayFocusItem {
    std::string eventIdUtf8;
    std::string courseCodeUtf8;
    std::string titleUtf8;
    std::string dueDateIsoUtf8;
    int daysRemaining = 0;
    double priorityScore = 0.0;
    bool urgent = false;
};

struct TodayFocusView {
    std::string todayIsoUtf8;
    std::vector<TodayFocusItem> orderedItems;
    std::vector<AcademicIngestion::EventConflictWarning> warnings;
    std::size_t pendingInboxCount = 0;
};

TodayFocusView BuildTodayFocusDashboard(
    AcademicIngestion::AcademicIngestionCenter& ingestionCenter,
    const std::string& todayIsoUtf8);

} // namespace DocStudio::StemSuperpowers
