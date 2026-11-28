// MatrixCsvFormatTest
// NOTA IMPORTANTE: Esta prueba valida UNICAMENTE el formato, esquema, IDs unicos,
// columnas obligatorias, reglas de separacion de roles y coherencia de estados del CSV
// de seguimiento de las 987 funciones (docs/matriz/matriz_987.csv o un CSV compatible).
// NO ejecuta, simula ni certifica que las 987 funciones funcionen en CuadernU.

#include "../core/utf_conv.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_totalChecks = 0;
int g_passedChecks = 0;
int g_failedChecks = 0;

void Check(bool cond, const char* expr, int line, const std::string& msg) {
    ++g_totalChecks;
    if (cond) {
        ++g_passedChecks;
    } else {
        ++g_failedChecks;
        std::cerr << "[FAIL] Line " << line << ": " << expr << " (" << msg << ")\n";
    }
}

#define CHECK_GATE(cond, msg) Check((cond), #cond, __LINE__, (msg))

// RFC-4180 CSV parser supporting quoted fields with embedded commas/newlines
std::vector<std::vector<std::string>> ParseCsvRows(const std::string& content) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> curRow;
    std::string curField;
    bool inQuotes = false;

    std::size_t i = 0;
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        i = 3;
    }

    while (i < content.size()) {
        const char c = content[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < content.size() && content[i + 1] == '"') {
                    curField.push_back('"');
                    i += 2;
                    continue;
                }
                inQuotes = false;
                ++i;
                continue;
            }
            curField.push_back(c);
            ++i;
        } else {
            if (c == '"') {
                inQuotes = true;
                ++i;
            } else if (c == ',') {
                curRow.push_back(std::move(curField));
                curField.clear();
                ++i;
            } else if (c == '\r' || c == '\n') {
                if (c == '\r' && i + 1 < content.size() && content[i + 1] == '\n') ++i;
                curRow.push_back(std::move(curField));
                curField.clear();
                if (!curRow.empty() && !(curRow.size() == 1 && curRow[0].empty())) {
                    rows.push_back(std::move(curRow));
                }
                curRow.clear();
                ++i;
            } else {
                curField.push_back(c);
                ++i;
            }
        }
    }
    if (!curField.empty() || !curRow.empty()) {
        curRow.push_back(std::move(curField));
        rows.push_back(std::move(curRow));
    }
    return rows;
}

struct MatrixValidationSummary {
    bool valid = false;
    int totalRows = 0;
    int uniqueIdCount = 0;
    int appCount = 0;
    int fullCount = 0;
    int partialCount = 0;
    int blockedCount = 0;
    int naCount = 0;
    int pendingCount = 0;
    int unknownStateCount = 0;
    int verifiedByOtherAgentCount = 0;
    int invalidReviewCount = 0;
    int selfReviewedViolations = 0;
    int missingEvidenceViolations = 0;
    int missingNotesViolations = 0;
    int missingPhaseOrCriteriaViolations = 0;
    int missingTestOnImplementedViolations = 0;
    bool hasRepoPlanSchema = false;
};

MatrixValidationSummary ValidateMatrixTable(const std::vector<std::vector<std::string>>& table, bool enforce987Count) {
    MatrixValidationSummary s{};
    if (table.size() < 2) return s;

    const auto& header = table.front();
    std::map<std::string, std::size_t> colIdx;
    for (std::size_t c = 0; c < header.size(); ++c) {
        colIdx[header[c]] = c;
    }

    auto hasCol = [&](const std::string& name) { return colIdx.find(name) != colIdx.end(); };
    auto getCol = [&](const std::vector<std::string>& row, const std::string& name) -> std::string {
        auto it = colIdx.find(name);
        if (it == colIdx.end() || it->second >= row.size()) return {};
        return row[it->second];
    };

    s.hasRepoPlanSchema = hasCol("fase") && hasCol("criterio_medible") && hasCol("prueba");

    std::set<std::string> uniqueIds;
    std::map<std::string, int> appCounts;

    for (std::size_t r = 1; r < table.size(); ++r) {
        const auto& row = table[r];
        ++s.totalRows;

        const std::string id = getCol(row, "id");
        const std::string app = getCol(row, "aplicacion");
        const std::string estado = getCol(row, "estado_implementacion");
        const std::string verif = getCol(row, "verificacion_independiente");
        const std::string resp = getCol(row, "responsable_implementacion");
        const std::string rev = getCol(row, "revisor_independiente");
        const std::string evid = getCol(row, "evidencia_pruebas");
        const std::string commit = getCol(row, "commit_pr");
        const std::string verProb = getCol(row, "version_probada");
        const std::string reviewDate = getCol(row, "fecha_verificacion");
        const std::string notas = getCol(row, "notas");
        const std::string fase = getCol(row, "fase");
        const std::string criterio = getCol(row, "criterio_medible");
        const std::string prueba = getCol(row, "prueba");

        if (!id.empty()) uniqueIds.insert(id);
        if (!app.empty()) appCounts[app]++;

        if (s.hasRepoPlanSchema) {
            if (fase.empty() || criterio.empty()) ++s.missingPhaseOrCriteriaViolations;
        }

        if (estado == "Implementado completamente") {
            ++s.fullCount;
            if (evid.empty() || verProb.empty() || commit.empty() || resp.empty()) ++s.missingEvidenceViolations;
            if (s.hasRepoPlanSchema && prueba.empty()) ++s.missingTestOnImplementedViolations;
        } else if (estado == "A medias") {
            ++s.partialCount;
            if (notas.empty()) ++s.missingNotesViolations;
            if (evid.empty() || verProb.empty()) ++s.missingEvidenceViolations;
        } else if (estado == "Bloqueado") {
            ++s.blockedCount;
            if (notas.empty()) ++s.missingNotesViolations;
        } else if (estado == "No aplica") {
            ++s.naCount;
            if (notas.empty()) ++s.missingNotesViolations;
        } else if (estado == "Pendiente") {
            ++s.pendingCount;
        } else {
            ++s.unknownStateCount;
        }

        if (verif == "Verificado por otro agente") {
            ++s.verifiedByOtherAgentCount;
            if (estado != "Implementado completamente" || reviewDate.empty()) ++s.invalidReviewCount;
            if (resp.empty() || rev.empty() || resp == rev) ++s.selfReviewedViolations;
        } else if (verif != "No verificado" && verif != "En revisión" && verif != "Rechazado por otro agente") {
            ++s.invalidReviewCount;
        }
    }

    s.uniqueIdCount = static_cast<int>(uniqueIds.size());
    s.appCount = static_cast<int>(appCounts.size());

    const bool countOk = enforce987Count
        ? (s.totalRows == 987 && s.uniqueIdCount == 987 && s.appCount == 10)
        : (s.totalRows > 0 && s.uniqueIdCount == s.totalRows);

    s.valid = countOk &&
        s.unknownStateCount == 0 &&
        (s.fullCount + s.partialCount + s.blockedCount + s.naCount + s.pendingCount == s.totalRows) &&
        s.invalidReviewCount == 0 &&
        s.selfReviewedViolations == 0 &&
        s.missingEvidenceViolations == 0 &&
        s.missingNotesViolations == 0 &&
        s.missingPhaseOrCriteriaViolations == 0 &&
        s.missingTestOnImplementedViolations == 0;
    return s;
}

void RunValidatorNegativeSelfTests() {
    // 1. Must reject unknown state
    {
        const std::string badCsv =
            "id,aplicacion,dominio,caracteristica,fase,criterio_medible,prueba,estado_implementacion,verificacion_independiente,responsable_implementacion,revisor_independiente,evidencia_pruebas,commit_pr,version_probada,fecha_verificacion,notas\n"
            "T-001,Goodnotes,INK,Prueba,Fase 3,Criterio,TestX,Inventado,No verificado,,,,,,,\n";
        const auto s = ValidateMatrixTable(ParseCsvRows(badCsv), false);
        CHECK_GATE(!s.valid && s.unknownStateCount == 1, "Negativo: rechaza estado fuera del catalogo oficial");
    }
    // 2. Must reject self-reviewed verification (responsable == revisor)
    {
        const std::string badCsv =
            "id,aplicacion,dominio,caracteristica,fase,criterio_medible,prueba,estado_implementacion,verificacion_independiente,responsable_implementacion,revisor_independiente,evidencia_pruebas,commit_pr,version_probada,fecha_verificacion,notas\n"
            "T-002,Goodnotes,INK,Prueba,Fase 3,Criterio,TestX,Implementado completamente,Verificado por otro agente,AgenteA,AgenteA,evidencia,abc123,v1,2026-11-28,ok\n";
        const auto s = ValidateMatrixTable(ParseCsvRows(badCsv), false);
        CHECK_GATE(!s.valid && s.selfReviewedViolations == 1, "Negativo: rechaza auto-verificacion responsable == revisor");
    }
    // 3. Must reject 'Implementado completamente' without automated test in repo schema
    {
        const std::string badCsv =
            "id,aplicacion,dominio,caracteristica,fase,criterio_medible,prueba,estado_implementacion,verificacion_independiente,responsable_implementacion,revisor_independiente,evidencia_pruebas,commit_pr,version_probada,fecha_verificacion,notas\n"
            "T-003,Goodnotes,INK,Prueba,Fase 3,Criterio,,Implementado completamente,No verificado,AgenteA,,evidencia,abc123,v1,,ok\n";
        const auto s = ValidateMatrixTable(ParseCsvRows(badCsv), false);
        CHECK_GATE(!s.valid && s.missingTestOnImplementedViolations == 1,
            "Negativo: rechaza fila 'Implementado completamente' sin nombre de prueba automatica");
    }
    // 4. Must reject 'No aplica' without justification notes
    {
        const std::string badCsv =
            "id,aplicacion,dominio,caracteristica,fase,criterio_medible,prueba,estado_implementacion,verificacion_independiente,responsable_implementacion,revisor_independiente,evidencia_pruebas,commit_pr,version_probada,fecha_verificacion,notas\n"
            "T-004,Goodnotes,INK,Prueba,No aplica,N/A,,No aplica,No verificado,,,,,,,\n";
        const auto s = ValidateMatrixTable(ParseCsvRows(badCsv), false);
        CHECK_GATE(!s.valid && s.missingNotesViolations == 1,
            "Negativo: rechaza 'No aplica' sin justificacion explicita en notas");
    }
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "[MatrixCsvFormatTest] NOTA: Esta prueba valida UNICAMENTE el formato, esquema, IDs unicos,\n"
              << "  columnas obligatorias y coherencia de estados del CSV de seguimiento (987 filas).\n"
              << "  NO ejecuta ni certifica las 987 funciones dentro de la aplicacion.\n";

    if (argc != 2) {
        std::cerr << "Uso: MatrixCsvFormatTest <matriz_987.csv | estado_implementacion.csv>\n";
        return 2;
    }

    RunValidatorNegativeSelfTests();

    const fs::path csvPath(DocStudio::Utf8ToWide(argv[1]));
    std::ifstream ifs(csvPath, std::ios::binary);
    CHECK_GATE(ifs.is_open(), "Abrir CSV de matriz de seguimiento");
    if (!ifs.is_open()) return 1;

    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const auto table = ParseCsvRows(raw);
    CHECK_GATE(table.size() == 988, "Exactamente 1 encabezado + 987 filas de requisitos");
    if (table.size() < 2) return 1;

    const auto s = ValidateMatrixTable(table, true);
    CHECK_GATE(s.uniqueIdCount == 987, "987 IDs no vacios y unicos");
    CHECK_GATE(s.appCount == 10, "10 aplicaciones de referencia presentes en la matriz");
    CHECK_GATE(s.unknownStateCount == 0, "0 estados fuera del catalogo oficial ESTADOS_Y_CRITERIOS");
    CHECK_GATE(s.fullCount + s.partialCount + s.blockedCount + s.naCount + s.pendingCount == 987,
               "Suma exacta de estados clasificados == 987");
    CHECK_GATE(s.invalidReviewCount == 0,
               "Las aprobaciones independientes corresponden a implementaciones completas y tienen fecha");
    CHECK_GATE(s.selfReviewedViolations == 0,
               "Separacion estricta: revisor_independiente != responsable_implementacion en toda fila verificada");
    CHECK_GATE(s.missingEvidenceViolations == 0,
               "Evidencia de pruebas y version probada presentes en toda fila Implementada o A medias");
    CHECK_GATE(s.missingNotesViolations == 0,
               "Justificacion tecnica explicita presente en toda fila A medias, Bloqueado o No aplica");
    if (s.hasRepoPlanSchema) {
        CHECK_GATE(s.missingPhaseOrCriteriaViolations == 0,
                   "Todas las filas del esquema del repo tienen 'fase' y 'criterio_medible'");
        CHECK_GATE(s.missingTestOnImplementedViolations == 0,
                   "Toda fila 'Implementado completamente' declara una prueba automatica en 'prueba'");
    }

    std::cout << "[MatrixCsvFormatTest] FORMATO SOLAMENTE | checks=" << g_passedChecks << "/" << g_totalChecks
              << " failed=" << g_failedChecks
              << " schema=" << (s.hasRepoPlanSchema ? "repo_v2" : "legacy")
              << " full=" << s.fullCount
              << " partial=" << s.partialCount
              << " pending=" << s.pendingCount
              << " blocked=" << s.blockedCount
              << " na=" << s.naCount
              << " independent_reviews=" << s.verifiedByOtherAgentCount << "\n";

    return (g_failedChecks == 0) ? 0 : 1;
}
