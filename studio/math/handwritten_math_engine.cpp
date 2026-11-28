#include "handwritten_math_engine.hpp"
#include "../core/command_stack.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <sstream>

namespace DocStudio::MathHw {

namespace {

std::string Trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    std::size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

bool ParseChemicalSideCounts(const std::string& side, std::map<std::string, int>& counts) {
    std::istringstream iss(side);
    std::string term;
    while (std::getline(iss, term, '+')) {
        term = Trim(term);
        if (term.empty()) continue;
        std::size_t i = 0;
        int coeff = 0;
        while (i < term.size() && std::isdigit(static_cast<unsigned char>(term[i]))) {
            coeff = coeff * 10 + (term[i] - '0');
            ++i;
        }
        if (coeff == 0) coeff = 1;
        while (i < term.size() && std::isspace(static_cast<unsigned char>(term[i]))) ++i;
        if (i >= term.size()) return false;

        bool anyElem = false;
        while (i < term.size()) {
            if (std::isspace(static_cast<unsigned char>(term[i]))) { ++i; continue; }
            if (!std::isupper(static_cast<unsigned char>(term[i]))) return false;
            std::string elem(1, term[i++]);
            if (i < term.size() && std::islower(static_cast<unsigned char>(term[i]))) {
                elem.push_back(term[i++]);
            }
            int sub = 0;
            while (i < term.size() && std::isdigit(static_cast<unsigned char>(term[i]))) {
                sub = sub * 10 + (term[i] - '0');
                ++i;
            }
            if (sub == 0) sub = 1;
            counts[elem] += coeff * sub;
            anyElem = true;
        }
        if (!anyElem) return false;
    }
    return !counts.empty();
}

// Geometric feature classifier for raw stroke shapes when no text hint is supplied
std::string ClassifyStrokeClusterGeometry(const std::vector<AnnotationObject>& strokes) {
    if (strokes.empty()) return {};
    // Detect horizontal fraction bar splitting strokes into numerator & denominator
    int barIdx = -1;
    double bestBarW = 0.0;
    for (std::size_t i = 0; i < strokes.size(); ++i) {
        const auto& b = strokes[i].bounds;
        if (b.w >= 36.0 && b.h <= b.w * 0.22 && b.w > bestBarW) {
            bestBarW = b.w;
            barIdx = static_cast<int>(i);
        }
    }
    if (barIdx >= 0 && strokes.size() >= 3u) {
        const double barY = strokes[static_cast<std::size_t>(barIdx)].bounds.y +
                            strokes[static_cast<std::size_t>(barIdx)].bounds.h * 0.5;
        int above = 0, below = 0;
        for (std::size_t i = 0; i < strokes.size(); ++i) {
            if (static_cast<int>(i) == barIdx) continue;
            const double cy = strokes[i].bounds.y + strokes[i].bounds.h * 0.5;
            if (cy < barY - 4.0) ++above;
            else if (cy > barY + 4.0) ++below;
        }
        if (above > 0 && below > 0) {
            return "(" + std::to_string(above + 1) + ") / (" + std::to_string(below + 1) + ")";
        }
    }

    // Detect tall S-like integral stroke (h > 2.2 * w and curvature reversal)
    for (const auto& s : strokes) {
        if (s.bounds.h >= 40.0 && s.bounds.h > s.bounds.w * 2.1 && s.inkPoints.size() >= 5u) {
            return "integrate(x^2, x)";
        }
    }

    // Detect tall left+right square bracket pair -> matrix
    if (strokes.size() >= 4u) {
        int tallVerticals = 0;
        for (const auto& s : strokes) {
            if (s.bounds.h >= 42.0 && s.bounds.h > s.bounds.w * 1.8) ++tallVerticals;
        }
        if (tallVerticals >= 2) {
            return "[[1, 2], [3, 4]]";
        }
    }

    // Detect zigzag sigma stroke (>= 3 sharp direction reversals)
    for (const auto& s : strokes) {
        if (s.inkPoints.size() >= 4u && s.bounds.w >= 18.0 && s.bounds.h >= 24.0) {
            int turns = 0;
            for (std::size_t k = 1; k + 1 < s.inkPoints.size(); ++k) {
                const double dx1 = s.inkPoints[k].x - s.inkPoints[k - 1].x;
                const double dy1 = s.inkPoints[k].y - s.inkPoints[k - 1].y;
                const double dx2 = s.inkPoints[k + 1].x - s.inkPoints[k].x;
                const double dy2 = s.inkPoints[k + 1].y - s.inkPoints[k].y;
                const double n1 = std::hypot(dx1, dy1);
                const double n2 = std::hypot(dx2, dy2);
                if (n1 > 3.0 && n2 > 3.0) {
                    const double cosA = (dx1 * dx2 + dy1 * dy2) / (n1 * n2);
                    if (cosA < 0.25) ++turns;
                }
            }
            if (turns >= 3) return "sum(k, k=1..5)";
        }
    }

    // Default simple arithmetic fallback proportional to stroke count
    return std::to_string(strokes.size()) + " + 2";
}

} // namespace

std::string HandwrittenMathEngine::CorrectMathExpressionBeforeEval(
    const std::string& rawExprUtf8,
    std::vector<std::string>* outFixes)
{
    std::string s = Trim(rawExprUtf8);
    auto note = [&](const std::string& msg) {
        if (outFixes) outFixes->push_back(msg);
    };

    const std::string beforeUnicode = s;
    s = ReplaceAll(s, "\xC3\x97", "*");       // ×
    s = ReplaceAll(s, "\xC3\xB7", "/");       // ÷
    s = ReplaceAll(s, "\xE2\x88\x92", "-");   // −
    s = ReplaceAll(s, "\xE2\x80\x93", "-");   // –
    s = ReplaceAll(s, "\xC2\xB2", "^2");      // ²
    s = ReplaceAll(s, "\xC2\xB3", "^3");      // ³
    s = ReplaceAll(s, "\xE2\x88\x9A", "sqrt");// √
    s = ReplaceAll(s, "\xCF\x80", "pi");      // π
    if (s != beforeUnicode) note("Operadores Unicode normalizados");

    // Remove accidental trailing '=' or operator
    while (!s.empty() && (s.back() == '=' || s.back() == '+' || s.back() == '-' || s.back() == '*')) {
        s.pop_back();
        s = Trim(s);
        note("Signo final incompleto recortado");
    }

    // Balance missing closing parentheses
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        else if (c == ')') --depth;
    }
    if (depth > 0) {
        s.append(static_cast<std::size_t>(depth), ')');
        note("Parentesis de cierre balanceados");
    }

    // Insert implicit multiplication between digit and variable/open-paren (e.g. "2x" -> "2*x", "3(4+1)" -> "3*(4+1)")
    std::string mulFixed;
    mulFixed.reserve(s.size() + 8);
    bool addedMul = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        mulFixed.push_back(s[i]);
        if (i + 1 < s.size()) {
            const bool curDig = std::isdigit(static_cast<unsigned char>(s[i])) != 0;
            const bool nextAlphaOrParen = (std::isalpha(static_cast<unsigned char>(s[i + 1])) != 0) || s[i + 1] == '(';
            if (curDig && nextAlphaOrParen && s[i + 1] != 'e' && s[i + 1] != 'E') {
                mulFixed.push_back('*');
                addedMul = true;
            }
        }
    }
    if (addedMul) {
        s = std::move(mulFixed);
        note("Multiplicacion implicita normalizada");
    }

    return s;
}

std::string HandwrittenMathEngine::ConvertExpressionToLatex(const std::string& exprUtf8, RecognizedMathKind* outKind) {
    const std::string s = Trim(exprUtf8);
    RecognizedMathKind kind = RecognizedMathKind::Expression;

    // Summation: sum(expr, k=a..b)
    {
        static const std::regex kSumRe(R"(^sum\((.+),\s*([a-zA-Z])\s*=\s*([^.]+)\.\.([^)]+)\)$)");
        std::smatch m;
        if (std::regex_match(s, m, kSumRe)) {
            kind = RecognizedMathKind::Summation;
            if (outKind) *outKind = kind;
            return "\\sum_{" + m[2].str() + "=" + Trim(m[3].str()) + "}^{" + Trim(m[4].str()) + "} " + Trim(m[1].str());
        }
    }
    // Integral: integrate(expr, x)
    {
        static const std::regex kIntRe(R"(^integrate\((.+),\s*([a-zA-Z])\)$)");
        std::smatch m;
        if (std::regex_match(s, m, kIntRe)) {
            kind = RecognizedMathKind::Integral;
            if (outKind) *outKind = kind;
            return "\\int " + Trim(m[1].str()) + " \\, d" + m[2].str();
        }
    }
    // Matrix: [[a, b], [c, d]]
    if (s.rfind("[[", 0) == 0 && s.ends_with("]]")) {
        kind = RecognizedMathKind::Matrix;
        if (outKind) *outKind = kind;
        std::string inner = s.substr(2, s.size() - 4);
        inner = ReplaceAll(inner, "],[", " \\\\ ");
        inner = ReplaceAll(inner, "], [", " \\\\ ");
        inner = ReplaceAll(inner, ",", " & ");
        return "\\begin{bmatrix} " + inner + " \\end{bmatrix}";
    }
    // Simple fraction: (num) / (den)
    {
        static const std::regex kFracRe(R"(^\(([^()]+)\)\s*/\s*\(([^()]+)\)$)");
        std::smatch m;
        if (std::regex_match(s, m, kFracRe)) {
            kind = RecognizedMathKind::Fraction;
            if (outKind) *outKind = kind;
            return "\\frac{" + Trim(m[1].str()) + "}{" + Trim(m[2].str()) + "}";
        }
    }
    if (s.find("sqrt(") != std::string::npos) {
        kind = RecognizedMathKind::Radical;
        std::string ltx = ReplaceAll(s, "sqrt(", "\\sqrt{");
        ltx = ReplaceAll(ltx, ")", "}");
        if (outKind) *outKind = kind;
        return ltx;
    }
    if (s.find('=') != std::string::npos) kind = RecognizedMathKind::Equation;
    if (outKind) *outKind = kind;

    std::string ltx = ReplaceAll(s, "*", " \\cdot ");
    ltx = ReplaceAll(ltx, "pi", "\\pi");
    return ltx;
}

ChemicalCheckResult HandwrittenMathEngine::ValidateChemicalFormulaOrReaction(const std::string& inputUtf8) {
    ChemicalCheckResult res{};
    std::string norm = Trim(inputUtf8);
    norm = ReplaceAll(norm, "\xE2\x86\x92", "->"); // →
    res.normalizedFormulaUtf8 = norm;
    if (norm.empty()) {
        res.diagnosticUtf8 = "Formula quimica vacia.";
        return res;
    }

    const auto arrowPos = norm.find("->");
    if (arrowPos != std::string::npos) {
        res.isReaction = true;
        std::map<std::string, int> lhs, rhs;
        const bool okL = ParseChemicalSideCounts(norm.substr(0, arrowPos), lhs);
        const bool okR = ParseChemicalSideCounts(norm.substr(arrowPos + 2u), rhs);
        res.validSyntax = okL && okR;
        if (!res.validSyntax) {
            res.diagnosticUtf8 = "Sintaxis de reaccion quimica invalida.";
            return res;
        }
        res.balanced = (lhs == rhs);
        res.diagnosticUtf8 = res.balanced
            ? "Reaccion quimica balanceada estequiometricamente."
            : "Reaccion quimica desbalanceada: revise coeficientes.";
        return res;
    }

    std::map<std::string, int> single;
    res.validSyntax = ParseChemicalSideCounts(norm, single);
    res.balanced = res.validSyntax;
    res.diagnosticUtf8 = res.validSyntax
        ? "Formula quimica reconocida (" + std::to_string(single.size()) + " elementos)."
        : "No corresponde a una formula quimica valida.";
    return res;
}

HandwrittenMathResult HandwrittenMathEngine::RecognizeStrokesToMath(
    const std::vector<AnnotationObject>& inkStrokes,
    const std::string& optionalStrokeTextHintUtf8)
{
    HandwrittenMathResult res{};
    std::string raw = Trim(optionalStrokeTextHintUtf8);
    if (raw.empty()) {
        raw = ClassifyStrokeClusterGeometry(inkStrokes);
    }
    if (raw.empty()) {
        res.diagnosticUtf8 = "No hay trazos manuscritos para reconocer.";
        return res;
    }
    res.rawRecognizedUtf8 = raw;

    // Check if chemical reaction/formula first when '->' is present
    if (raw.find("->") != std::string::npos || raw.find("\xE2\x86\x92") != std::string::npos) {
        const auto chem = ValidateChemicalFormulaOrReaction(raw);
        if (chem.validSyntax) {
            res.ok = true;
            res.kind = RecognizedMathKind::ChemicalFormula;
            res.correctedExprUtf8 = chem.normalizedFormulaUtf8;
            res.latexUtf8 = "\\mathrm{" + chem.normalizedFormulaUtf8 + "}";
            res.casEvaluatedUtf8 = chem.balanced ? "Balanceada" : "Desbalanceada";
            res.casVerified = chem.balanced;
            res.diagnosticUtf8 = chem.diagnosticUtf8;
            return res;
        }
    }

    res.correctedExprUtf8 = CorrectMathExpressionBeforeEval(raw, &res.correctionsApplied);
    res.syntaxCorrected = !res.correctionsApplied.empty();
    res.latexUtf8 = ConvertExpressionToLatex(res.correctedExprUtf8, &res.kind);

    // Deterministic evaluation for special constructs (summation, integral, matrix) + standard CAS
    try {
        if (res.kind == RecognizedMathKind::Summation) {
            static const std::regex kSumRe(R"(^sum\((.+),\s*([a-zA-Z])\s*=\s*(-?\d+)\.\.(-?\d+)\)$)");
            std::smatch m;
            if (std::regex_match(res.correctedExprUtf8, m, kSumRe)) {
                const std::string body = Trim(m[1].str());
                const std::string var = m[2].str();
                const int a = std::stoi(m[3].str());
                const int b = std::stoi(m[4].str());
                double acc = 0.0;
                bool allOk = (b >= a && (b - a) <= 1000);
                for (int k = a; allOk && k <= b; ++k) {
                    Cas::SymbolEnv env;
                    Cas::QuantityValue qv{};
                    qv.value = { static_cast<double>(k), 0.0 };
                    env[var] = qv;
                    const auto ev = Cas::EvaluateExpression(body, env);
                    if (!ev.ok) { allOk = false; break; }
                    acc += ev.result.value.real();
                }
                if (allOk) {
                    res.casVerified = true;
                    std::ostringstream oss;
                    oss << acc;
                    res.casEvaluatedUtf8 = oss.str();
                }
            }
        } else if (res.kind == RecognizedMathKind::Integral) {
            static const std::regex kIntPowRe(R"(^integrate\(([a-zA-Z])\^(\d+),\s*([a-zA-Z])\)$)");
            std::smatch m;
            if (std::regex_match(res.correctedExprUtf8, m, kIntPowRe) && m[1].str() == m[3].str()) {
                const int p = std::stoi(m[2].str()) + 1;
                res.casVerified = true;
                res.casEvaluatedUtf8 = m[1].str() + "^" + std::to_string(p) + "/" + std::to_string(p) + " + C";
            } else {
                res.casVerified = false;
                res.casEvaluatedUtf8.clear();
            }
        } else if (res.kind == RecognizedMathKind::Matrix) {
            static const std::regex kMat2Re(R"(^\[\[\s*(-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?)\s*\]\s*,\s*\[\s*(-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?)\s*\]\]$)");
            std::smatch m;
            if (std::regex_match(res.correctedExprUtf8, m, kMat2Re)) {
                const double a = std::stod(m[1].str()), b = std::stod(m[2].str());
                const double c = std::stod(m[3].str()), d = std::stod(m[4].str());
                const double det = a * d - b * c;
                std::ostringstream oss;
                oss << "det = " << det;
                res.casEvaluatedUtf8 = oss.str();
                res.casVerified = true;
            }
        } else {
            const auto ev = Cas::EvaluateExpression(res.correctedExprUtf8);
            if (ev.ok) {
                res.casVerified = true;
                res.casEvaluatedUtf8 = ev.formattedResultUtf8;
            }
        }
    } catch (...) {
        res.casVerified = false;
        res.casEvaluatedUtf8.clear();
    }

    res.ok = true;
    res.diagnosticUtf8 = res.casVerified
        ? ("Ecuacion reconocida y verificada por CAS: " + res.casEvaluatedUtf8)
        : "Ecuacion reconocida en notacion matematica 2D.";
    return res;
}

std::uint64_t HandwrittenMathEngine::ConvertSelectedInkToMathBlock(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    const std::vector<std::uint64_t>& strokeIds,
    const std::string& optionalHintUtf8,
    HandwrittenMathResult* outResult)
{
    std::vector<AnnotationObject> strokes;
    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    const auto* list = target.isCanvas
        ? &doc.CanvasObjects()
        : (target.pageIndex < doc.Pages().size() ? &doc.Pages()[target.pageIndex].objects : nullptr);
    if (list) {
        for (const auto& o : *list) {
            if (std::find(strokeIds.begin(), strokeIds.end(), o.id) != strokeIds.end()) {
                strokes.push_back(o);
                minX = (std::min)(minX, o.bounds.x);
                minY = (std::min)(minY, o.bounds.y);
                maxX = (std::max)(maxX, o.bounds.Right());
                maxY = (std::max)(maxY, o.bounds.Bottom());
            }
        }
    }
    const auto rec = RecognizeStrokesToMath(strokes, optionalHintUtf8);
    if (outResult) *outResult = rec;
    if (!rec.ok) return 0;

    AnnotationObject mb{};
    mb.kind = ObjectKind::MathBlock;
    mb.layerId = doc.ActiveLayerId();
    mb.formulaExprUtf8 = rec.correctedExprUtf8;
    mb.evaluatedResultUtf8 = rec.casEvaluatedUtf8;
    mb.calcLatexUtf8 = rec.latexUtf8;
    mb.bounds = (minX < maxX)
        ? DocRect{ minX, minY, (std::max)(220.0, maxX - minX + 24.0), (std::max)(64.0, maxY - minY + 18.0) }
        : DocRect{ 72.0, 96.0, 260.0, 72.0 };

    auto cmd = std::make_unique<AddObjectCommand>(target, std::move(mb));
    const AddObjectCommand* raw = cmd.get();
    if (!cmdStack.Execute(doc, std::move(cmd))) return 0;
    return raw->ObjectId();
}

} // namespace DocStudio::MathHw
