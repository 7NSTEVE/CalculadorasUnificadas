#pragma once

#include "engineering_cas.hpp"
#include "../core/command_stack.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio::MathHw {

enum class RecognizedMathKind : std::uint8_t {
    Expression = 0,
    Equation = 1,
    Fraction = 2,
    Summation = 3,
    Integral = 4,
    Matrix = 5,
    Radical = 6,
    ChemicalFormula = 7
};

struct HandwrittenMathResult {
    bool ok = false;
    RecognizedMathKind kind = RecognizedMathKind::Expression;
    std::string rawRecognizedUtf8;
    std::string correctedExprUtf8;
    std::string latexUtf8;
    std::string casEvaluatedUtf8;
    bool casVerified = false;
    bool syntaxCorrected = false;
    std::vector<std::string> correctionsApplied;
    std::string diagnosticUtf8;
};

struct ChemicalCheckResult {
    bool validSyntax = false;
    bool isReaction = false;
    bool balanced = false;
    std::string normalizedFormulaUtf8;
    std::string diagnosticUtf8;
};

class HandwrittenMathEngine {
public:
    // Recognizes handwritten strokes (or stroke clusters with optional text hints) into
    // structured mathematical notation (fractions, summations, integrals, matrices, equations)
    // and evaluates deterministically with Engineering CAS.
    static HandwrittenMathResult RecognizeStrokesToMath(
        const std::vector<AnnotationObject>& inkStrokes,
        const std::string& optionalStrokeTextHintUtf8 = "");

    // Fixes common handwritten math transcription errors before CAS evaluation:
    // implicit multiplication (2x -> 2*x), Unicode operators, unbalanced parentheses,
    // summation/integral/matrix canonicalization.
    static std::string CorrectMathExpressionBeforeEval(
        const std::string& rawExprUtf8,
        std::vector<std::string>* outFixes = nullptr);

    // Converts recognized math expression into clean LaTeX suitable for clipboard/LaTeX editors
    static std::string ConvertExpressionToLatex(const std::string& exprUtf8, RecognizedMathKind* outKind = nullptr);

    // Validates and checks stoichiometric balance of chemical formulas & reactions (e.g. "2 H2 + O2 -> 2 H2O")
    static ChemicalCheckResult ValidateChemicalFormulaOrReaction(const std::string& inputUtf8);

    // Inserts or updates a MathBlock on DocumentModel from recognized strokes (undoable)
    static std::uint64_t ConvertSelectedInkToMathBlock(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        const std::vector<std::uint64_t>& strokeIds,
        const std::string& optionalHintUtf8 = "",
        HandwrittenMathResult* outResult = nullptr);
};

} // namespace DocStudio::MathHw
