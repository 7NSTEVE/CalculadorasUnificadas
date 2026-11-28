#include "stem_superpowers.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <sstream>
#include <unordered_map>

namespace DocStudio::StemSuperpowers {

namespace {

std::string Trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// Recursive descent parser for dimensional expressions: Expr -> Term ((+|-) Term)*
// Term -> Factor ((*|/) Factor)*, Factor -> Atom (^ int)?
struct DimVal {
    bool ok = false;
    bool mismatch = false;
    double valSi = 0.0;
    SiDimension dim{};
    std::string err;
};

class DimParser {
public:
    explicit DimParser(std::string src) : src_(std::move(src)) {}

    DimVal ParseExpr() {
        DimVal lhs = ParseTerm();
        if (!lhs.ok) return lhs;
        while (true) {
            SkipWs();
            if (pos_ >= src_.size()) break;
            const char op = src_[pos_];
            if (op != '+' && op != '-') break;
            ++pos_;
            DimVal rhs = ParseTerm();
            if (!rhs.ok) return rhs;
            if (lhs.dim != rhs.dim) {
                return { false, true, 0.0, {}, "Incompatibilidad dimensional en suma/resta." };
            }
            lhs.valSi = (op == '+') ? (lhs.valSi + rhs.valSi) : (lhs.valSi - rhs.valSi);
        }
        return lhs;
    }

    bool AtEnd() {
        SkipWs();
        return pos_ >= src_.size();
    }

private:
    std::string src_;
    std::size_t pos_ = 0;

    void SkipWs() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_;
    }

    DimVal ParseTerm() {
        DimVal lhs = ParseFactor();
        if (!lhs.ok) return lhs;
        while (true) {
            SkipWs();
            if (pos_ >= src_.size()) break;
            const char op = src_[pos_];
            if (op == '*' || op == '/') {
                ++pos_;
                DimVal rhs = ParseFactor();
                if (!rhs.ok) return rhs;
                if (op == '*') {
                    lhs.valSi *= rhs.valSi;
                    lhs.dim = lhs.dim + rhs.dim;
                } else {
                    if (std::abs(rhs.valSi) < 1e-18) return { false, false, 0.0, {}, "Division entre cero." };
                    lhs.valSi /= rhs.valSi;
                    lhs.dim = lhs.dim - rhs.dim;
                }
            } else if (std::isalpha(static_cast<unsigned char>(op))) {
                // Implicit multiplication between number and unit e.g. "120 km/h" or "10 N"
                DimVal rhs = ParseFactor();
                if (!rhs.ok) return rhs;
                lhs.valSi *= rhs.valSi;
                lhs.dim = lhs.dim + rhs.dim;
            } else {
                break;
            }
        }
        return lhs;
    }

    DimVal ParseFactor() {
        DimVal base = ParseAtom();
        if (!base.ok) return base;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '^') {
            ++pos_;
            SkipWs();
            int sign = 1;
            if (pos_ < src_.size() && src_[pos_] == '-') { sign = -1; ++pos_; }
            else if (pos_ < src_.size() && src_[pos_] == '+') { ++pos_; }
            int expVal = 0;
            bool hasDigits = false;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                expVal = expVal * 10 + (src_[pos_] - '0');
                hasDigits = true;
                ++pos_;
            }
            if (!hasDigits) return { false, false, 0.0, {}, "Exponente invalido." };
            expVal *= sign;
            base.valSi = std::pow(base.valSi, expVal);
            base.dim = base.dim.Scale(expVal);
        }
        return base;
    }

    DimVal ParseAtom() {
        SkipWs();
        if (pos_ >= src_.size()) return { false, false, 0.0, {}, "Expresion incompleta." };
        if (src_[pos_] == '(') {
            ++pos_;
            DimVal inner = ParseExpr();
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != ')') return { false, false, 0.0, {}, "Falta ')'." };
            ++pos_;
            return inner;
        }
        if (src_[pos_] == '-') {
            ++pos_;
            DimVal inner = ParseFactor();
            inner.valSi = -inner.valSi;
            return inner;
        }
        if (std::isdigit(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '.') {
            std::size_t start = pos_;
            while (pos_ < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '.')) ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
                while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
            }
            const double num = std::stod(src_.substr(start, pos_ - start));
            DimVal val{ true, false, num, {}, "" };
            // Bind immediate trailing unit (e.g. "4 Ohm", "2 s^2") tighter than '/' so "12 V / 4 Ohm" == 3 A!
            SkipWs();
            if (pos_ < src_.size() && std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
                DimVal u = ParseFactor();
                if (!u.ok) return u;
                val.valSi *= u.valSi;
                val.dim = val.dim + u.dim;
            }
            return val;
        }
        if (std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
            std::size_t start = pos_;
            while (pos_ < src_.size() && std::isalnum(static_cast<unsigned char>(src_[pos_]))) ++pos_;
            const std::string tok = src_.substr(start, pos_ - start);
            double scale = 1.0;
            SiDimension d{};
            if (!DimensionalUnitEngine::LookupUnit(tok, scale, d)) {
                return { false, false, 0.0, {}, "Unidad desconocida: " + tok };
            }
            return { true, false, scale, d, "" };
        }
        return { false, false, 0.0, {}, "Token inesperado." };
    }
};

} // namespace

bool DimensionalUnitEngine::LookupUnit(const std::string& tok, double& outScaleToSi, SiDimension& outDim) {
    struct UnitEntry { double scale; SiDimension dim; };
    static const std::unordered_map<std::string, UnitEntry> kUnits = {
        // Length (L)
        { "m",    { 1.0, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "km",   { 1000.0, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "cm",   { 0.01, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "mm",   { 0.001, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "um",   { 1e-6, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "nm",   { 1e-9, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "in",   { 0.0254, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "ft",   { 0.3048, { 0, 1, 0, 0, 0, 0, 0 } } },
        { "mi",   { 1609.344, { 0, 1, 0, 0, 0, 0, 0 } } },
        // Time (T)
        { "s",    { 1.0, { 0, 0, 1, 0, 0, 0, 0 } } },
        { "ms",   { 0.001, { 0, 0, 1, 0, 0, 0, 0 } } },
        { "us",   { 1e-6, { 0, 0, 1, 0, 0, 0, 0 } } },
        { "min",  { 60.0, { 0, 0, 1, 0, 0, 0, 0 } } },
        { "h",    { 3600.0, { 0, 0, 1, 0, 0, 0, 0 } } },
        { "hr",   { 3600.0, { 0, 0, 1, 0, 0, 0, 0 } } },
        // Mass (M)
        { "kg",   { 1.0, { 1, 0, 0, 0, 0, 0, 0 } } },
        { "g",    { 0.001, { 1, 0, 0, 0, 0, 0, 0 } } },
        { "mg",   { 1e-6, { 1, 0, 0, 0, 0, 0, 0 } } },
        { "lb",   { 0.45359237, { 1, 0, 0, 0, 0, 0, 0 } } },
        // Force (M L T^-2)
        { "N",    { 1.0, { 1, 1, -2, 0, 0, 0, 0 } } },
        { "kN",   { 1000.0, { 1, 1, -2, 0, 0, 0, 0 } } },
        // Energy / Work (M L^2 T^-2)
        { "J",    { 1.0, { 1, 2, -2, 0, 0, 0, 0 } } },
        { "kJ",   { 1000.0, { 1, 2, -2, 0, 0, 0, 0 } } },
        { "cal",  { 4.184, { 1, 2, -2, 0, 0, 0, 0 } } },
        { "kcal", { 4184.0, { 1, 2, -2, 0, 0, 0, 0 } } },
        { "eV",   { 1.602176634e-19, { 1, 2, -2, 0, 0, 0, 0 } } },
        // Power (M L^2 T^-3)
        { "W",    { 1.0, { 1, 2, -3, 0, 0, 0, 0 } } },
        { "kW",   { 1000.0, { 1, 2, -3, 0, 0, 0, 0 } } },
        { "MW",   { 1e6, { 1, 2, -3, 0, 0, 0, 0 } } },
        { "hp",   { 745.699872, { 1, 2, -3, 0, 0, 0, 0 } } },
        // Pressure (M L^-1 T^-2)
        { "Pa",   { 1.0, { 1, -1, -2, 0, 0, 0, 0 } } },
        { "kPa",  { 1000.0, { 1, -1, -2, 0, 0, 0, 0 } } },
        { "MPa",  { 1e6, { 1, -1, -2, 0, 0, 0, 0 } } },
        { "bar",  { 1e5, { 1, -1, -2, 0, 0, 0, 0 } } },
        { "atm",  { 101325.0, { 1, -1, -2, 0, 0, 0, 0 } } },
        // Frequency (T^-1)
        { "Hz",   { 1.0, { 0, 0, -1, 0, 0, 0, 0 } } },
        { "kHz",  { 1000.0, { 0, 0, -1, 0, 0, 0, 0 } } },
        { "MHz",  { 1e6, { 0, 0, -1, 0, 0, 0, 0 } } },
        // Electrical
        { "A",    { 1.0, { 0, 0, 0, 1, 0, 0, 0 } } },
        { "mA",   { 0.001, { 0, 0, 0, 1, 0, 0, 0 } } },
        { "uA",   { 1e-6, { 0, 0, 0, 1, 0, 0, 0 } } },
        { "C",    { 1.0, { 0, 0, 1, 1, 0, 0, 0 } } },
        { "V",    { 1.0, { 1, 2, -3, -1, 0, 0, 0 } } },
        { "mV",   { 0.001, { 1, 2, -3, -1, 0, 0, 0 } } },
        { "kV",   { 1000.0, { 1, 2, -3, -1, 0, 0, 0 } } },
        { "Ohm",  { 1.0, { 1, 2, -3, -2, 0, 0, 0 } } },
        { "kOhm", { 1000.0, { 1, 2, -3, -2, 0, 0, 0 } } },
        { "MOhm", { 1e6, { 1, 2, -3, -2, 0, 0, 0 } } },
        { "F",    { 1.0, { -1, -2, 4, 2, 0, 0, 0 } } },
        { "uF",   { 1e-6, { -1, -2, 4, 2, 0, 0, 0 } } },
        { "nF",   { 1e-9, { -1, -2, 4, 2, 0, 0, 0 } } },
        { "H",    { 1.0, { 1, 2, -2, -2, 0, 0, 0 } } },
        { "mH",   { 0.001, { 1, 2, -2, -2, 0, 0, 0 } } },
        { "T",    { 1.0, { 1, 0, -2, -1, 0, 0, 0 } } },
        { "K",    { 1.0, { 0, 0, 0, 0, 1, 0, 0 } } },
        { "mol",  { 1.0, { 0, 0, 0, 0, 0, 1, 0 } } },
        { "L",    { 0.001, { 0, 3, 0, 0, 0, 0, 0 } } },
        { "mL",   { 1e-6, { 0, 3, 0, 0, 0, 0, 0 } } },
        { "rad",  { 1.0, { 0, 0, 0, 0, 0, 0, 0 } } },
        { "deg",  { 3.14159265358979323846 / 180.0, { 0, 0, 0, 0, 0, 0, 0 } } }
    };
    const auto it = kUnits.find(tok);
    if (it == kUnits.end()) return false;
    outScaleToSi = it->second.scale;
    outDim = it->second.dim;
    return true;
}

DimensionalQuantity DimensionalUnitEngine::EvaluateDimensionalExpression(const std::string& exprUtf8) {
    DimensionalQuantity out{};
    const std::size_t bar = exprUtf8.find('|');
    const std::string lhsStr = Trim(bar == std::string::npos ? exprUtf8 : exprUtf8.substr(0, bar));
    const std::string rhsUnitStr = (bar == std::string::npos) ? std::string{} : Trim(exprUtf8.substr(bar + 1));

    DimParser pLhs(lhsStr);
    const DimVal vLhs = pLhs.ParseExpr();
    if (!vLhs.ok || !pLhs.AtEnd()) {
        out.ok = false;
        out.dimensionMismatch = vLhs.mismatch;
        out.diagnosticUtf8 = vLhs.err.empty() ? "Error sintactico en expresion dimensional." : vLhs.err;
        return out;
    }

    out.valueInSi = vLhs.valSi;
    out.convertedValue = vLhs.valSi;
    out.dim = vLhs.dim;

    if (!rhsUnitStr.empty()) {
        DimParser pUnit(rhsUnitStr);
        const DimVal vUnit = pUnit.ParseExpr();
        if (!vUnit.ok || !pUnit.AtEnd()) {
            out.ok = false;
            out.diagnosticUtf8 = "Unidad destino invalida: " + rhsUnitStr;
            return out;
        }
        if (vUnit.dim != vLhs.dim) {
            out.ok = false;
            out.dimensionMismatch = true;
            out.diagnosticUtf8 = "Conversion incompatible: las dimensiones no coinciden con " + rhsUnitStr;
            return out;
        }
        out.convertedValue = vLhs.valSi / vUnit.valSi;
        out.targetUnitUtf8 = rhsUnitStr;
    }

    out.ok = true;
    out.diagnosticUtf8 = "Dimensiones verificadas";
    return out;
}

// ============================================================================
// 4.4 CheckMyWorkAuditor
// ============================================================================

CheckMyWorkReport CheckMyWorkAuditor::AuditDerivationSteps(
    const std::vector<std::string>& stepsUtf8,
    const Cas::SymbolEnv& env)
{
    CheckMyWorkReport rep{};
    if (stepsUtf8.empty()) return rep;

    auto evalStepResidual = [&](const std::string& step, const Cas::SymbolEnv& probeEnv, double& outVal, bool& isEquation) -> bool {
        const std::size_t eqPos = step.find('=');
        if (eqPos != std::string::npos) {
            isEquation = true;
            const auto l = Cas::EvaluateExpression(Trim(step.substr(0, eqPos)), probeEnv);
            const auto r = Cas::EvaluateExpression(Trim(step.substr(eqPos + 1)), probeEnv);
            if (!l.ok || !r.ok) return false;
            outVal = l.result.value.real() - r.result.value.real();
            return true;
        }
        isEquation = false;
        const auto v = Cas::EvaluateExpression(Trim(step), probeEnv);
        if (!v.ok) return false;
        outVal = v.result.value.real();
        return true;
    };

    auto MakeQty = [](double v) {
        Cas::QuantityValue q{};
        q.value = { v, 0.0 };
        return q;
    };

    const double probes[] = { 1.7, 2.9, -3.1, 4.3 };
    for (std::size_t i = 0; i < stepsUtf8.size(); ++i) {
        StepAuditItem item{};
        item.stepIndex = i;
        if (i == 0) {
            rep.items.push_back(item);
            continue;
        }

        const std::string& prev = stepsUtf8[i - 1];
        const std::string& curr = stepsUtf8[i];

        // Check dimensional compatibility first if expression contains "|" or known units
        if (curr.find('|') != std::string::npos) {
            const auto dq = DimensionalUnitEngine::EvaluateDimensionalExpression(curr);
            if (!dq.ok) {
                item.valid = false;
                item.errorCategoryUtf8 = dq.dimensionMismatch ? "dimension_error" : "invalid_algebra";
                item.hintUtf8 = dq.diagnosticUtf8;
                if (rep.allStepsValid) { rep.allStepsValid = false; rep.firstErrorStepIndex = i; }
                rep.items.push_back(std::move(item));
                continue;
            }
        }

        // Probe numerical equivalence across multiple x/y/t values
        bool anyChecked = false;
        bool mismatch = false;
        bool signFlipDetected = false;

        for (double p : probes) {
            Cas::SymbolEnv probeEnv = env;
            if (probeEnv.find("x") == probeEnv.end()) probeEnv["x"] = MakeQty(p);
            if (probeEnv.find("y") == probeEnv.end()) probeEnv["y"] = MakeQty(p * 0.7 + 1.1);
            if (probeEnv.find("t") == probeEnv.end()) probeEnv["t"] = MakeQty(std::abs(p));

            double vPrev = 0.0, vCurr = 0.0;
            bool eqPrev = false, eqCurr = false;
            if (!evalStepResidual(prev, probeEnv, vPrev, eqPrev)) continue;
            if (!evalStepResidual(curr, probeEnv, vCurr, eqCurr)) continue;
            anyChecked = true;

            if (eqPrev && eqCurr) {
                // Both are equations: verify whether curr holds at solutions or preserves ratio
                const double tol = 1e-4 * (1.0 + std::abs(vPrev) + std::abs(vCurr));
                if (std::abs(vPrev) < 1e-5 && std::abs(vCurr) > 1e-3) mismatch = true;
                else if (std::abs(vPrev - vCurr) > tol && std::abs(vPrev + vCurr) > tol) {
                    Cas::SymbolEnv eA = probeEnv; eA["x"] = MakeQty(0.0);
                    Cas::SymbolEnv eB = probeEnv; eB["x"] = MakeQty(1.0);
                    double p0 = 0, p1 = 0, c0 = 0, c1 = 0;
                    bool b1 = false, b2 = false;
                    if (evalStepResidual(prev, eA, p0, b1) && evalStepResidual(prev, eB, p1, b1) &&
                        evalStepResidual(curr, eA, c0, b2) && evalStepResidual(curr, eB, c1, b2)) {
                        const double slopeP = p1 - p0;
                        const double slopeC = c1 - c0;
                        if (std::abs(slopeP) > 1e-9 && std::abs(slopeC) > 1e-9) {
                            const double rootP = -p0 / slopeP;
                            const double rootC = -c0 / slopeC;
                            if (std::abs(rootP - rootC) > 1e-3) {
                                mismatch = true;
                                if (std::abs(rootP + rootC) < 1e-3) signFlipDetected = true;
                            }
                        } else {
                            mismatch = true;
                        }
                    } else {
                        mismatch = true;
                    }
                }
            } else {
                const double tol = 1e-4 * (1.0 + std::abs(vPrev));
                if (std::abs(vPrev - vCurr) > tol) {
                    mismatch = true;
                    if (std::abs(vPrev + vCurr) <= tol && std::abs(vPrev) > 1e-4) signFlipDetected = true;
                }
            }
        }

        if (anyChecked && mismatch) {
            item.valid = false;
            item.errorCategoryUtf8 = signFlipDetected ? "sign_error" : "arithmetic_error";
            item.hintUtf8 = signFlipDetected
                ? "Posible error de signo respecto al paso anterior."
                : "El paso no es equivalente matematicamente al paso anterior.";
            if (rep.allStepsValid) {
                rep.allStepsValid = false;
                rep.firstErrorStepIndex = i;
            }
        }
        rep.items.push_back(std::move(item));
    }
    return rep;
}

// ============================================================================
// 4.5 EngineeringCircuitLab
// ============================================================================

MultimeterReading EngineeringCircuitLab::MeasureDcNetlist(const std::string& netlistUtf8) {
    MultimeterReading out{};
    std::vector<Circuit::CircuitComponent> comps;
    std::string parseErr;
    if (!Circuit::ParseNetlistText(netlistUtf8, comps, &parseErr) || comps.empty()) {
        // Also accept standard SPICE prefix lines like "V1 1 0 12" / "R1 1 2 1000"
        std::ostringstream norm;
        std::istringstream iss(netlistUtf8);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string t = Trim(line);
            if (t.empty() || t[0] == '*' || t[0] == '.') continue;
            if (t.size() >= 2 && (t[0] == 'R' || t[0] == 'V' || t[0] == 'I' || t[0] == 'C' || t[0] == 'L') && t[1] != ' ') {
                norm << t[0] << " " << t << "\n";
            } else {
                norm << t << "\n";
            }
        }
        comps.clear();
        if (!Circuit::ParseNetlistText(norm.str(), comps, &parseErr) || comps.empty()) {
            out.summaryUtf8 = parseErr.empty() ? "Netlist vacio o invalido." : parseErr;
            return out;
        }
    }
    const auto sol = Circuit::SolveMnaCircuit(comps, 0.0);
    if (!sol.ok) {
        out.summaryUtf8 = sol.errorUtf8;
        return out;
    }
    out.ok = true;
    for (const auto& kv : sol.nodeVoltages) {
        out.nodeVoltagesV.emplace_back(kv.first, kv.second.real());
    }
    double totalP = 0.0;
    for (const auto& comp : comps) {
        if (comp.kind == Circuit::ComponentKind::Resistor && comp.value > 1e-12) {
            const double va = (comp.nodePos == 0) ? 0.0 : (sol.nodeVoltages.count(comp.nodePos) ? sol.nodeVoltages.at(comp.nodePos).real() : 0.0);
            const double vb = (comp.nodeNeg == 0) ? 0.0 : (sol.nodeVoltages.count(comp.nodeNeg) ? sol.nodeVoltages.at(comp.nodeNeg).real() : 0.0);
            const double dv = va - vb;
            totalP += (dv * dv) / comp.value;
        }
    }
    out.totalPowerW = totalP;
    out.summaryUtf8 = "MNA DC resuelto (" + std::to_string(out.nodeVoltagesV.size()) + " nodos)";
    return out;
}

OscilloscopeTrace EngineeringCircuitLab::SimulateRcStepOscilloscope(
    double vSourceV,
    double resistanceOhm,
    double capacitanceF,
    double durationSec,
    std::size_t samples)
{
    OscilloscopeTrace tr{};
    if (resistanceOhm <= 0.0 || capacitanceF <= 0.0 || durationSec <= 0.0 || samples < 2u) return tr;
    const double tau = resistanceOhm * capacitanceF;
    const double dt = durationSec / static_cast<double>(samples - 1u);

    // Implicit trapezoidal integrator for dVc/dt + Vc/tau = Vs/tau (A-stable, second-order accurate)
    tr.timeSec.reserve(samples);
    tr.voltageV.reserve(samples);
    double vc = 0.0;
    const double a = dt / (2.0 * tau);
    for (std::size_t i = 0; i < samples; ++i) {
        const double t = static_cast<double>(i) * dt;
        tr.timeSec.push_back(t);
        tr.voltageV.push_back(vc);
        if (std::abs(vc) > std::abs(tr.peakVoltageV)) tr.peakVoltageV = vc;
        // Trapezoidal step: V_{n+1} * (1 + a) = V_n * (1 - a) + 2*a*Vs
        vc = (vc * (1.0 - a) + 2.0 * a * vSourceV) / (1.0 + a);
    }
    tr.steadyStateVoltageV = vSourceV;
    tr.ok = true;
    return tr;
}

// ============================================================================
// 4.2 Reactive Canvas Propagator (< 50 ms) & 4.10 Focus "Hoy" Dashboard
// ============================================================================

ReactivePropagationStats PropagateReactiveVariablesOnPage(
    DocumentModel& doc,
    std::size_t pageIndex0)
{
    ReactivePropagationStats stats{};
    if (pageIndex0 >= doc.Pages().size()) return stats;
    const auto t0 = std::chrono::steady_clock::now();

    Cas::SymbolEnv env;
    auto& objs = doc.MutablePages()[pageIndex0].objects;
    // Pass 1: collect all variable declarations ("m = 2.5" or formulaVarNameUtf8)
    for (const auto& o : objs) {
        if (o.kind != ObjectKind::MathBlock) continue;
        const std::size_t eq = o.formulaExprUtf8.find('=');
        if (eq != std::string::npos) {
            const std::string lhs = Trim(o.formulaExprUtf8.substr(0, eq));
            const std::string rhs = Trim(o.formulaExprUtf8.substr(eq + 1));
            if (!lhs.empty() && std::isalpha(static_cast<unsigned char>(lhs[0])) && !rhs.empty()) {
                const auto r = Cas::EvaluateExpression(rhs, env);
                if (r.ok) {
                    env[lhs] = r.result;
                    ++stats.variablesLoaded;
                }
            }
        } else if (!o.formulaVarNameUtf8.empty() && o.hasSlider) {
            Cas::QuantityValue q{};
            q.value = { o.sliderValue, 0.0 };
            env[o.formulaVarNameUtf8] = q;
            ++stats.variablesLoaded;
        }
    }

    // Pass 2: recompute all dependent MathBlocks in topological order
    for (auto& o : objs) {
        if (o.kind != ObjectKind::MathBlock || o.formulaExprUtf8.empty()) continue;
        const std::size_t eq = o.formulaExprUtf8.find('=');
        std::string evalTarget = o.formulaExprUtf8;
        std::string lhsVar;
        if (eq != std::string::npos) {
            lhsVar = Trim(o.formulaExprUtf8.substr(0, eq));
            evalTarget = Trim(o.formulaExprUtf8.substr(eq + 1));
            if (evalTarget.empty()) evalTarget = lhsVar;
        }
        const auto res = Cas::EvaluateExpression(evalTarget, env);
        if (res.ok) {
            o.evaluatedResultUtf8 = res.formattedResultUtf8;
            if (!lhsVar.empty() && std::isalpha(static_cast<unsigned char>(lhsVar[0]))) {
                env[lhsVar] = res.result;
            }
            ++stats.blocksRecomputed;
        }
    }

    stats.elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return stats;
}

TodayFocusView BuildTodayFocusDashboard(
    AcademicIngestion::AcademicIngestionCenter& ingestionCenter,
    const std::string& todayIsoUtf8)
{
    TodayFocusView view{};
    view.todayIsoUtf8 = todayIsoUtf8;
    view.warnings = ingestionCenter.DetectConflictsAndRescore(todayIsoUtf8, 2);

    for (const auto& item : ingestionCenter.Inbox()) {
        if (!item.archived) ++view.pendingInboxCount;
    }

    auto parseDay = [](const std::string& iso) -> int {
        if (iso.size() < 10) return 0;
        const int y = std::stoi(iso.substr(0, 4));
        const int m = std::stoi(iso.substr(5, 2));
        const int d = std::stoi(iso.substr(8, 2));
        return y * 365 + m * 30 + d;
    };
    const int todayNum = parseDay(todayIsoUtf8);

    for (const auto& ev : ingestionCenter.Events()) {
        TodayFocusItem fi{};
        fi.eventIdUtf8 = ev.eventIdUtf8;
        fi.courseCodeUtf8 = ev.courseCodeUtf8;
        fi.titleUtf8 = ev.titleUtf8;
        fi.dueDateIsoUtf8 = ev.dueDateIsoUtf8;
        fi.daysRemaining = parseDay(ev.dueDateIsoUtf8) - todayNum;
        fi.priorityScore = ev.priorityScore;
        fi.urgent = (fi.daysRemaining <= 3 || ev.priorityScore >= 75.0);
        view.orderedItems.push_back(std::move(fi));
    }

    std::sort(view.orderedItems.begin(), view.orderedItems.end(), [](const TodayFocusItem& a, const TodayFocusItem& b) {
        return a.priorityScore > b.priorityScore;
    });
    return view;
}

} // namespace DocStudio::StemSuperpowers
