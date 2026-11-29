#include "handwritten_math_engine.hpp"
#include "../core/command_stack.hpp"

#ifdef _WIN32
#include "../pdf/winrt_adapters.hpp"
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <map>
#include <numeric>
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

std::string FormatCleanNumber(double v) {
    if (std::abs(v) < 1e-12) return "0";
    const double rounded = std::round(v);
    if (std::abs(v - rounded) < 1e-9 && std::abs(rounded) < 1e15) {
        return std::to_string(static_cast<long long>(rounded));
    }
    std::ostringstream oss;
    oss << std::setprecision(10) << v;
    return oss.str();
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

bool ContainsPlausibleMathTokens(const std::string& s) {
    bool hasAlnum = false;
    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            hasAlnum = true;
        } else if (!std::isspace(c) &&
                   c != '+' && c != '-' && c != '*' && c != '/' && c != '^' &&
                   c != '=' && c != '(' && c != ')' && c != '[' && c != ']' &&
                   c != ',' && c != '.' && c != '>' && c != '_') {
            // Allow UTF-8 multibyte math operators normalized later (×, ÷, −, π, √, ², ³)
            if (c < 0x80u) return false;
        }
    }
    return hasAlnum;
}

// Extracts pre-recognized HTR words ordered strictly left-to-right per line, or queries
// offline Windows Ink/OCR recognizer. NEVER invents expressions from stroke counts or shapes.
std::string RecognizeLinearStrokeSequenceReal(const std::vector<AnnotationObject>& strokes) {
    if (strokes.empty()) return {};

    std::vector<const AnnotationObject*> ordered;
    ordered.reserve(strokes.size());
    for (const auto& s : strokes) {
        if (!s.inkPoints.empty()) ordered.push_back(&s);
    }
    if (ordered.empty()) return {};

    // Strict total order: sort by X, breaking ties by Y and ID
    std::sort(ordered.begin(), ordered.end(), [](const AnnotationObject* a, const AnnotationObject* b) {
        if (a->bounds.x != b->bounds.x) return a->bounds.x < b->bounds.x;
        if (a->bounds.y != b->bounds.y) return a->bounds.y < b->bounds.y;
        return a->id < b->id;
    });

    // 1. Check if strokes carry genuine HTR labels (e.g. from background HTR or synthesized ink)
    bool allHaveHtr = true;
    for (const auto* s : ordered) {
        if (Trim(s->htrRecognizedTextUtf8).empty()) {
            allHaveHtr = false;
            break;
        }
    }
    if (allHaveHtr) {
        std::ostringstream oss;
        std::string prevWord;
        double prevRight = -1e18;
        for (const auto* s : ordered) {
            const std::string w = Trim(s->htrRecognizedTextUtf8);
            // Multi-stroke glyphs from the same word cluster overlap or sit tightly together
            if (w == prevWord && s->bounds.x <= prevRight + (std::max)(14.0, s->bounds.h * 0.75)) {
                prevRight = (std::max)(prevRight, s->bounds.Right());
                continue;
            }
            if (!prevWord.empty()) oss << ' ';
            oss << w;
            prevWord = w;
            prevRight = s->bounds.Right();
        }
        const std::string joined = Trim(oss.str());
        if (ContainsPlausibleMathTokens(joined)) return joined;
    }

#ifdef _WIN32
    // Reject accidental sub-6pt raw stylus specks before OCR/InkAnalyzer upscaling can hallucinate a glyph
    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    for (const auto* s : ordered) {
        for (const auto& pt : s->inkPoints) {
            minX = (std::min)(minX, pt.x);
            minY = (std::min)(minY, pt.y);
            maxX = (std::max)(maxX, pt.x);
            maxY = (std::max)(maxY, pt.y);
        }
    }
    if (minX <= maxX && ((maxX - minX) >= 6.0 || (maxY - minY) >= 6.0)) {
        // 2. Query real offline Windows InkRecognizer / Windows.Media.Ocr adapter
        const HtrOutput htr = WinRtInkHtrAdapter::RecognizeStrokes(strokes, "en-US");
        if (htr.recognized) {
            const std::string candidate = Trim(htr.textUtf8);
            if (!candidate.empty() && ContainsPlausibleMathTokens(candidate)) {
                return candidate;
            }
        }
    }
#endif

    // Honest refusal: never fabricate expressions like "integrate(x^2, x)" or "N + 2"
    return {};
}

// Recursive 2D spatial layout analyzer (fractions with real numerator/denominator & superscripts).
// Returns empty string whenever any sub-part cannot be genuinely recognized.
std::string Recognize2DMathStrokesReal(const std::vector<AnnotationObject>& strokes, int depth = 0) {
    if (strokes.empty() || depth > 4) return {};

    // 1. Detect a genuine horizontal fraction bar with real strokes above AND below
    int bestBarIdx = -1;
    double bestBarW = 0.0;
    for (std::size_t i = 0; i < strokes.size(); ++i) {
        const auto& b = strokes[i].bounds;
        if (b.w >= 32.0 && b.h <= b.w * 0.22 && b.w > bestBarW) {
            const double barY = b.y + b.h * 0.5;
            bool hasAbove = false;
            bool hasBelow = false;
            for (std::size_t j = 0; j < strokes.size(); ++j) {
                if (j == i) continue;
                const auto& sb = strokes[j].bounds;
                const bool xOverlap = (sb.Right() >= b.x - 10.0) && (sb.x <= b.Right() + 10.0);
                if (!xOverlap) continue;
                const double cy = sb.y + sb.h * 0.5;
                if (cy < barY - 3.0) hasAbove = true;
                else if (cy > barY + 3.0) hasBelow = true;
            }
            if (hasAbove && hasBelow) {
                bestBarW = b.w;
                bestBarIdx = static_cast<int>(i);
            }
        }
    }

    if (bestBarIdx >= 0 && strokes.size() >= 3u) {
        const auto& bar = strokes[static_cast<std::size_t>(bestBarIdx)].bounds;
        const double barY = bar.y + bar.h * 0.5;
        std::vector<AnnotationObject> leftCtx, above, below, rightCtx;
        for (std::size_t i = 0; i < strokes.size(); ++i) {
            if (static_cast<int>(i) == bestBarIdx) continue;
            const auto& sb = strokes[i].bounds;
            if (sb.Right() < bar.x - 8.0) {
                leftCtx.push_back(strokes[i]);
            } else if (sb.x > bar.Right() + 8.0) {
                rightCtx.push_back(strokes[i]);
            } else {
                const double cy = sb.y + sb.h * 0.5;
                if (cy < barY) above.push_back(strokes[i]);
                else below.push_back(strokes[i]);
            }
        }
        const std::string numExpr = Recognize2DMathStrokesReal(above, depth + 1);
        const std::string denExpr = Recognize2DMathStrokesReal(below, depth + 1);
        if (numExpr.empty() || denExpr.empty()) {
            return {};
        }
        std::string full;
        if (!leftCtx.empty()) {
            const std::string l = Recognize2DMathStrokesReal(leftCtx, depth + 1);
            if (l.empty()) return {};
            full += l + " ";
        }
        full += "(" + numExpr + ") / (" + denExpr + ")";
        if (!rightCtx.empty()) {
            const std::string r = Recognize2DMathStrokesReal(rightCtx, depth + 1);
            if (r.empty()) return {};
            full += " " + r;
        }
        return full;
    }

    // 2. Detect genuine 2D spatial superscript (contiguous elevated smaller cluster shifted above-right of an anchor stroke,
    //    followed optionally by right-hand baseline continuation such as "x^2 + 1" or "a^2 + b^2")
    if (strokes.size() >= 2u && depth <= 3) {
        std::vector<std::size_t> order(strokes.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return strokes[a].bounds.x < strokes[b].bounds.x;
        });

        auto unionRect = [](const DocRect& a, const DocRect& b) -> DocRect {
            const double x0 = (std::min)(a.x, b.x);
            const double y0 = (std::min)(a.y, b.y);
            const double x1 = (std::max)(a.Right(), b.Right());
            const double y1 = (std::max)(a.Bottom(), b.Bottom());
            return { x0, y0, x1 - x0, y1 - y0 };
        };

        for (std::size_t supStart = 1; supStart < order.size(); ++supStart) {
            const DocRect& anchor = strokes[order[supStart - 1]].bounds;
            if (anchor.h < 14.0) continue;

            std::size_t supEnd = supStart;
            double prevRight = anchor.Right();
            while (supEnd < order.size()) {
                const DocRect& cand = strokes[order[supEnd]].bounds;
                const double candCenterY = cand.y + cand.h * 0.5;
                const bool isElevated = (candCenterY < anchor.y + anchor.h * 0.40) &&
                                        (cand.Bottom() < anchor.Bottom() - anchor.h * 0.18);
                const bool isSmaller = cand.h <= anchor.h * 0.85;
                const bool isAdjacentRight = (cand.x >= anchor.Right() - anchor.w * 0.30) &&
                                             (cand.x <= prevRight + anchor.h * 1.5);
                if (isElevated && isSmaller && isAdjacentRight) {
                    prevRight = (std::max)(prevRight, cand.Right());
                    ++supEnd;
                } else {
                    break;
                }
            }
            if (supEnd == supStart) continue;

            DocRect supBox = strokes[order[supStart]].bounds;
            for (std::size_t i = supStart + 1; i < supEnd; ++i) {
                supBox = unionRect(supBox, strokes[order[i]].bounds);
            }

            std::vector<AnnotationObject> baseStrokes, supStrokes, tailStrokes;
            for (std::size_t i = 0; i < supStart; ++i) baseStrokes.push_back(strokes[order[i]]);
            for (std::size_t i = supStart; i < supEnd; ++i) supStrokes.push_back(strokes[order[i]]);
            for (std::size_t i = supEnd; i < order.size(); ++i) tailStrokes.push_back(strokes[order[i]]);

            const std::string baseExpr = Recognize2DMathStrokesReal(baseStrokes, depth + 1);
            const std::string supExpr = Recognize2DMathStrokesReal(supStrokes, depth + 1);
            if (!baseExpr.empty() && !supExpr.empty()) {
                const bool atomicSup = supExpr.size() == 1 ||
                    std::all_of(supExpr.begin(), supExpr.end(), [](unsigned char ch) { return std::isalnum(ch) != 0; });
                std::string combined = atomicSup ? (baseExpr + "^" + supExpr) : (baseExpr + "^(" + supExpr + ")");
                if (!tailStrokes.empty()) {
                    const std::string tailExpr = Recognize2DMathStrokesReal(tailStrokes, depth + 1);
                    if (tailExpr.empty()) return {};
                    combined += " " + tailExpr;
                }
                return combined;
            }
        }
    }

    return RecognizeLinearStrokeSequenceReal(strokes);
}

// Symbolic polynomial/elementary integrator with numerical derivative verification
bool TryIntegrateSymbolicVerified(
    const std::string& integrandRaw,
    const std::string& var,
    std::string& outAntiderivUtf8)
{
    if (var.size() != 1 || !std::isalpha(static_cast<unsigned char>(var[0]))) return false;
    const std::string expr = ReplaceAll(Trim(integrandRaw), " ", "");
    if (expr.empty()) return false;

    // Split top-level + / - outside parentheses
    std::vector<std::string> terms;
    int depth = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < expr.size(); ++i) {
        const char c = expr[i];
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        else if (depth == 0 && i > start && (c == '+' || c == '-')) {
            terms.push_back(expr.substr(start, i - start));
            start = i;
        }
    }
    terms.push_back(expr.substr(start));

    std::vector<std::string> integratedTerms;
    const std::string vEsc = var;
    const std::regex kConstRe(R"(^[+-]?\d+(?:\.\d+)?$)");
    const std::regex kVarPowRe("^([+-]?(?:\\d+(?:\\.\\d+)?)?\\*?)?" + vEsc + "(?:\\^([+-]?\\d+(?:\\.\\d+)?))?$");
    const std::regex kTrigExpRe("^([+-]?(?:\\d+(?:\\.\\d+)?)?\\*?)?(sin|cos|exp)\\(" + vEsc + "\\)$");

    auto parseCoeff = [](const std::string& rawC) -> double {
        std::string c = rawC;
        if (!c.empty() && c.back() == '*') c.pop_back();
        if (c.empty() || c == "+") return 1.0;
        if (c == "-") return -1.0;
        return std::stod(c);
    };

    for (const auto& t : terms) {
        std::smatch m;
        if (std::regex_match(t, m, kConstRe)) {
            const double c = std::stod(t);
            if (std::abs(c) < 1e-12) continue;
            integratedTerms.push_back(FormatCleanNumber(c) + "*" + var);
        } else if (std::regex_match(t, m, kVarPowRe)) {
            const double c = parseCoeff(m[1].str());
            const double p = m[2].matched ? std::stod(m[2].str()) : 1.0;
            if (std::abs(p + 1.0) < 1e-12) {
                integratedTerms.push_back(FormatCleanNumber(c) + "*ln(abs(" + var + "))");
            } else {
                const double newP = p + 1.0;
                const double newC = c / newP;
                const std::string pStr = FormatCleanNumber(newP);
                const double newCRounded = std::round(newC);
                if (std::abs(newC - 1.0) < 1e-9) {
                    integratedTerms.push_back(var + "^" + pStr);
                } else if (std::abs(newC + 1.0) < 1e-9) {
                    integratedTerms.push_back("-" + var + "^" + pStr);
                } else if (std::abs(c - std::round(c)) < 1e-9 && std::abs(newP - std::round(newP)) < 1e-9 &&
                           std::abs(newC - newCRounded) > 1e-9) {
                    // Preserve exact rational form like x^3/3 or 3*x^2/2
                    const std::string cPrefix = (std::abs(c - 1.0) < 1e-9) ? ""
                        : (std::abs(c + 1.0) < 1e-9 ? "-" : (FormatCleanNumber(c) + "*"));
                    integratedTerms.push_back(cPrefix + var + "^" + pStr + "/" + pStr);
                } else {
                    integratedTerms.push_back(FormatCleanNumber(newC) + "*" + var + "^" + pStr);
                }
            }
        } else if (std::regex_match(t, m, kTrigExpRe)) {
            const double c = parseCoeff(m[1].str());
            const std::string fn = m[2].str();
            if (fn == "sin") integratedTerms.push_back(FormatCleanNumber(-c) + "*cos(" + var + ")");
            else if (fn == "cos") integratedTerms.push_back(FormatCleanNumber(c) + "*sin(" + var + ")");
            else integratedTerms.push_back(FormatCleanNumber(c) + "*exp(" + var + ")");
        } else {
            return false;
        }
    }

    if (integratedTerms.empty()) {
        outAntiderivUtf8 = "C";
        return true;
    }

    std::string anti;
    for (std::size_t i = 0; i < integratedTerms.size(); ++i) {
        std::string term = integratedTerms[i];
        if (i == 0) {
            anti = term;
        } else if (!term.empty() && term[0] == '-') {
            anti += " - " + term.substr(1);
        } else {
            anti += " + " + term;
        }
    }

    // Independent numerical verification: d/dx[anti] == integrand at non-singular sample points
    constexpr double kSamples[] = { 0.7, 1.3, 2.1 };
    constexpr double kH = 1e-5;
    int verifiedPts = 0;
    for (double x0 : kSamples) {
        Cas::SymbolEnv env0, envP, envM;
        env0[var].value = { x0, 0.0 };
        envP[var].value = { x0 + kH, 0.0 };
        envM[var].value = { x0 - kH, 0.0 };
        const auto f0 = Cas::EvaluateExpression(integrandRaw, env0);
        const auto fp = Cas::EvaluateExpression(anti, envP);
        const auto fm = Cas::EvaluateExpression(anti, envM);
        if (!f0.ok || !fp.ok || !fm.ok) continue;
        const double deriv = (fp.result.value.real() - fm.result.value.real()) / (2.0 * kH);
        const double target = f0.result.value.real();
        const double tol = 1e-4 * (1.0 + std::abs(target));
        if (std::abs(deriv - target) > tol) return false;
        ++verifiedPts;
    }
    if (verifiedPts == 0) return false;

    outAntiderivUtf8 = anti + " + C";
    return true;
}

// General N×N real matrix parser and Gaussian elimination determinant
bool TryComputeMatrixDeterminant(const std::string& expr, double& outDet) {
    if (!expr.starts_with("[[") || !expr.ends_with("]]")) return false;
    std::vector<std::vector<double>> mat;
    std::size_t i = 1;
    while (i + 1 < expr.size()) {
        while (i + 1 < expr.size() && (std::isspace(static_cast<unsigned char>(expr[i])) || expr[i] == ',')) ++i;
        if (i + 1 >= expr.size()) break;
        if (expr[i] != '[') return false;
        const std::size_t closePos = expr.find(']', i + 1);
        if (closePos == std::string::npos) return false;
        const std::string rowStr = expr.substr(i + 1, closePos - (i + 1));
        std::istringstream riss(rowStr);
        std::string cell;
        std::vector<double> row;
        while (std::getline(riss, cell, ',')) {
            const auto ev = Cas::EvaluateExpression(Trim(cell));
            if (!ev.ok) return false;
            row.push_back(ev.result.value.real());
        }
        if (row.empty()) return false;
        mat.push_back(std::move(row));
        i = closePos + 1;
    }
    const std::size_t n = mat.size();
    if (n == 0) return false;
    for (const auto& r : mat) {
        if (r.size() != n) return false; // Determinant defined only for square matrices
    }

    double detSign = 1.0;
    for (std::size_t col = 0; col < n; ++col) {
        std::size_t pivot = col;
        for (std::size_t r = col + 1; r < n; ++r) {
            if (std::abs(mat[r][col]) > std::abs(mat[pivot][col])) pivot = r;
        }
        if (std::abs(mat[pivot][col]) < 1e-14) {
            outDet = 0.0;
            return true;
        }
        if (pivot != col) {
            std::swap(mat[pivot], mat[col]);
            detSign = -detSign;
        }
        for (std::size_t r = col + 1; r < n; ++r) {
            const double factor = mat[r][col] / mat[col][col];
            for (std::size_t c = col; c < n; ++c) {
                mat[r][c] -= factor * mat[col][c];
            }
        }
    }
    double det = detSign;
    for (std::size_t k = 0; k < n; ++k) det *= mat[k][k];
    outDet = det;
    return true;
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

    // Insert implicit multiplication between digit/')' and variable/open-paren
    // (e.g. "2x" -> "2*x", "3(4+1)" -> "3*(4+1)", "2exp(x)" -> "2*exp(x)", "(a+b)(c+d)" -> "(a+b)*(c+d)"),
    // while preserving scientific notation like "1.5e-3" or "2E6".
    std::string mulFixed;
    mulFixed.reserve(s.size() + 8);
    bool addedMul = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        mulFixed.push_back(s[i]);
        if (i + 1 < s.size()) {
            const unsigned char cur = static_cast<unsigned char>(s[i]);
            const unsigned char nxt = static_cast<unsigned char>(s[i + 1]);
            const bool curDig = std::isdigit(cur) != 0;
            const bool curCloseParen = (s[i] == ')');
            const bool nextAlphaOrParen = (std::isalpha(nxt) != 0) || s[i + 1] == '(';
            const bool nextDig = std::isdigit(nxt) != 0;

            bool isSciNotation = false;
            if (curDig && (s[i + 1] == 'e' || s[i + 1] == 'E') && i + 2 < s.size()) {
                const unsigned char afterE = static_cast<unsigned char>(s[i + 2]);
                if (std::isdigit(afterE) != 0) {
                    isSciNotation = true;
                } else if ((s[i + 2] == '+' || s[i + 2] == '-') && i + 3 < s.size() &&
                           std::isdigit(static_cast<unsigned char>(s[i + 3])) != 0) {
                    isSciNotation = true;
                }
            }

            if ((curDig && nextAlphaOrParen && !isSciNotation) ||
                (curCloseParen && (nextAlphaOrParen || nextDig))) {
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

namespace {

std::string ConvertBalancedSqrtToLatex(const std::string& expr) {
    std::string out;
    out.reserve(expr.size() + 12);
    std::size_t i = 0;
    while (i < expr.size()) {
        if (i + 5 <= expr.size() && expr.compare(i, 5, "sqrt(") == 0 &&
            (i == 0 || (!std::isalnum(static_cast<unsigned char>(expr[i - 1])) && expr[i - 1] != '_'))) {
            int depth = 1;
            std::size_t k = i + 5;
            while (k < expr.size() && depth > 0) {
                if (expr[k] == '(') ++depth;
                else if (expr[k] == ')') --depth;
                if (depth > 0) ++k;
            }
            if (depth == 0) {
                const std::string inner = ConvertBalancedSqrtToLatex(expr.substr(i + 5, k - (i + 5)));
                out += "\\sqrt{" + inner + "}";
                i = k + 1;
                continue;
            }
        }
        out.push_back(expr[i]);
        ++i;
    }
    return out;
}

bool TrySplitBalancedParenthesizedFraction(const std::string& s, std::string& outNum, std::string& outDen) {
    if (s.size() < 7 || s.front() != '(' || s.back() != ')') return false;
    int depth = 0;
    std::size_t firstClose = std::string::npos;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') {
            --depth;
            if (depth < 0) return false;
            if (depth == 0) {
                firstClose = i;
                break;
            }
        }
    }
    if (firstClose == std::string::npos || firstClose + 1 >= s.size()) return false;
    std::size_t p = firstClose + 1;
    while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    if (p >= s.size() || s[p] != '/') return false;
    ++p;
    while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    if (p >= s.size() || s[p] != '(') return false;

    int denDepth = 0;
    std::size_t denClose = std::string::npos;
    for (std::size_t i = p; i < s.size(); ++i) {
        if (s[i] == '(') ++denDepth;
        else if (s[i] == ')') {
            --denDepth;
            if (denDepth < 0) return false;
            if (denDepth == 0) {
                denClose = i;
                break;
            }
        }
    }
    if (denClose != s.size() - 1) return false;
    outNum = Trim(s.substr(1, firstClose - 1));
    outDen = Trim(s.substr(p + 1, denClose - (p + 1)));
    return !outNum.empty() && !outDen.empty();
}

bool LooksLikePlainMultiWordProse(const std::string& raw) {
    // Two or more alphabetical words of length >= 2 separated by whitespace with no math operators/digits/parens
    bool hasMathPunct = false;
    for (unsigned char ch : raw) {
        if (std::isdigit(ch) || ch == '+' || ch == '-' || ch == '*' || ch == '/' ||
            ch == '^' || ch == '=' || ch == '(' || ch == ')' || ch == '[' || ch == ']' ||
            ch == '\\' || ch >= 0x80u) {
            hasMathPunct = true;
            break;
        }
    }
    if (hasMathPunct) return false;
    std::istringstream iss(raw);
    std::string w1, w2;
    if ((iss >> w1) && (iss >> w2)) {
        return w1.size() >= 2 && w2.size() >= 2;
    }
    return false;
}

bool IsSyntacticallyValidMathConstruct(const std::string& corrected, RecognizedMathKind kind) {
    if (corrected.empty()) return false;
    if (kind == RecognizedMathKind::Summation) {
        static const std::regex kSumAnyRe(R"(^sum\((.+),\s*([a-zA-Z])\s*=\s*([^.]+)\.\.([^)]+)\)$)");
        std::smatch m;
        if (!std::regex_match(corrected, m, kSumAnyRe)) return false;
        Cas::MathJsonNode bodyAst{}, aAst{}, bAst{};
        return Cas::ParseExpressionToMathJson(Trim(m[1].str()), bodyAst) &&
               Cas::ParseExpressionToMathJson(Trim(m[3].str()), aAst) &&
               Cas::ParseExpressionToMathJson(Trim(m[4].str()), bAst);
    }
    if (kind == RecognizedMathKind::Integral) {
        static const std::regex kDefIntAnyRe(R"(^integrate\((.+),\s*([a-zA-Z])\s*=\s*([^.]+)\.\.([^)]+)\)$)");
        static const std::regex kIndefIntAnyRe(R"(^integrate\((.+),\s*([a-zA-Z])\)$)");
        std::smatch m;
        Cas::MathJsonNode bodyAst{};
        if (std::regex_match(corrected, m, kDefIntAnyRe)) {
            Cas::MathJsonNode aAst{}, bAst{};
            return Cas::ParseExpressionToMathJson(Trim(m[1].str()), bodyAst) &&
                   Cas::ParseExpressionToMathJson(Trim(m[3].str()), aAst) &&
                   Cas::ParseExpressionToMathJson(Trim(m[4].str()), bAst);
        }
        if (std::regex_match(corrected, m, kIndefIntAnyRe)) {
            return Cas::ParseExpressionToMathJson(Trim(m[1].str()), bodyAst);
        }
        return false;
    }
    if (kind == RecognizedMathKind::Matrix) {
        double det = 0.0;
        if (TryComputeMatrixDeterminant(corrected, det)) return true;
        return corrected.size() >= 6 && corrected.rfind("[[", 0) == 0 && corrected.ends_with("]]");
    }
    const auto eqPos = corrected.find('=');
    if (eqPos != std::string::npos) {
        if (corrected.find('=', eqPos + 1) != std::string::npos) return false;
        const std::string lhs = Trim(corrected.substr(0, eqPos));
        const std::string rhs = Trim(corrected.substr(eqPos + 1));
        if (lhs.empty() || rhs.empty()) return false;
        Cas::MathJsonNode astL{}, astR{};
        return Cas::ParseExpressionToMathJson(lhs, astL) &&
               Cas::ParseExpressionToMathJson(rhs, astR);
    }
    Cas::MathJsonNode ast{};
    return Cas::ParseExpressionToMathJson(corrected, ast);
}

} // namespace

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
    // Definite integral: integrate(expr, x=a..b)
    {
        static const std::regex kDefIntRe(R"(^integrate\((.+),\s*([a-zA-Z])\s*=\s*([^.]+)\.\.([^)]+)\)$)");
        std::smatch m;
        if (std::regex_match(s, m, kDefIntRe)) {
            kind = RecognizedMathKind::Integral;
            if (outKind) *outKind = kind;
            return "\\int_{" + Trim(m[3].str()) + "}^{" + Trim(m[4].str()) + "} " + Trim(m[1].str()) + " \\, d" + m[2].str();
        }
    }
    // Indefinite integral: integrate(expr, x)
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
    // Balanced fraction: (num) / (den), supporting nested parens and radicals inside num/den
    {
        std::string numPart, denPart;
        if (TrySplitBalancedParenthesizedFraction(s, numPart, denPart)) {
            kind = RecognizedMathKind::Fraction;
            if (outKind) *outKind = kind;
            return "\\frac{" + ConvertExpressionToLatex(numPart, nullptr) + "}{" +
                   ConvertExpressionToLatex(denPart, nullptr) + "}";
        }
    }
    auto collapseSpaces = [](const std::string& in) -> std::string {
        std::string out;
        out.reserve(in.size());
        bool prevSp = false;
        for (char ch : in) {
            if (ch == ' ') {
                if (!prevSp) { out.push_back(' '); prevSp = true; }
            } else {
                out.push_back(ch);
                prevSp = false;
            }
        }
        return Trim(out);
    };
    if (s.find("sqrt(") != std::string::npos) {
        kind = RecognizedMathKind::Radical;
        std::string ltx = ConvertBalancedSqrtToLatex(s);
        ltx = ReplaceAll(ltx, "*", " \\cdot ");
        ltx = ReplaceAll(ltx, "pi", "\\pi");
        if (outKind) *outKind = kind;
        return collapseSpaces(ltx);
    }
    if (s.find('=') != std::string::npos) kind = RecognizedMathKind::Equation;
    if (outKind) *outKind = kind;

    std::string ltx = ReplaceAll(s, "*", " \\cdot ");
    ltx = ReplaceAll(ltx, "pi", "\\pi");
    return collapseSpaces(ltx);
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
        raw = Recognize2DMathStrokesReal(inkStrokes);
    }
    if (raw.empty()) {
        res.ok = false;
        res.casVerified = false;
        res.diagnosticUtf8 = inkStrokes.empty()
            ? "No hay trazos manuscritos para reconocer."
            : "No se pudieron reconocer con certeza los simbolos manuscritos; confirme o edite la expresion (nunca se inventan expresiones).";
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

    if (LooksLikePlainMultiWordProse(raw)) {
        res.ok = false;
        res.casVerified = false;
        res.diagnosticUtf8 = "El texto reconocido corresponde a prosa ordinaria y no a una expresion matematica.";
        return res;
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
                bool allOk = (b >= a && (b - a) <= 10000);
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
                    res.casEvaluatedUtf8 = FormatCleanNumber(acc);
                }
            }
        } else if (res.kind == RecognizedMathKind::Integral) {
            static const std::regex kDefIntRe(R"(^integrate\((.+),\s*([a-zA-Z])\s*=\s*([^.]+)\.\.([^)]+)\)$)");
            static const std::regex kIndefIntRe(R"(^integrate\((.+),\s*([a-zA-Z])\)$)");
            std::smatch m;
            if (std::regex_match(res.correctedExprUtf8, m, kDefIntRe)) {
                const std::string body = Trim(m[1].str());
                const std::string var = m[2].str();
                const auto evA = Cas::EvaluateExpression(Trim(m[3].str()));
                const auto evB = Cas::EvaluateExpression(Trim(m[4].str()));
                if (evA.ok && evB.ok) {
                    const double a = evA.result.value.real();
                    const double b = evB.result.value.real();
                    // Composite Simpson's rule with 200 subintervals
                    constexpr int kN = 200;
                    const double h = (b - a) / kN;
                    double sum = 0.0;
                    bool okSimp = true;
                    for (int i = 0; i <= kN; ++i) {
                        Cas::SymbolEnv env;
                        env[var].value = { a + i * h, 0.0 };
                        const auto fv = Cas::EvaluateExpression(body, env);
                        if (!fv.ok) { okSimp = false; break; }
                        const double w = (i == 0 || i == kN) ? 1.0 : ((i % 2 == 1) ? 4.0 : 2.0);
                        sum += w * fv.result.value.real();
                    }
                    if (okSimp) {
                        res.casVerified = true;
                        res.casEvaluatedUtf8 = FormatCleanNumber(sum * h / 3.0);
                    }
                }
            } else if (std::regex_match(res.correctedExprUtf8, m, kIndefIntRe)) {
                std::string anti;
                if (TryIntegrateSymbolicVerified(Trim(m[1].str()), m[2].str(), anti)) {
                    res.casVerified = true;
                    res.casEvaluatedUtf8 = anti;
                }
            }
        } else if (res.kind == RecognizedMathKind::Matrix) {
            double det = 0.0;
            if (TryComputeMatrixDeterminant(res.correctedExprUtf8, det)) {
                res.casEvaluatedUtf8 = "det = " + FormatCleanNumber(det);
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

    if (!res.casVerified && !IsSyntacticallyValidMathConstruct(res.correctedExprUtf8, res.kind)) {
        res.ok = false;
        res.latexUtf8.clear();
        res.diagnosticUtf8 = "Sintaxis matematica invalida o incompleta; revise la expresion reconocida.";
        return res;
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
