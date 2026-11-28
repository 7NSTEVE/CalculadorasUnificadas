#include "cuadernu_ipad_bridge.h"

#include "../app_core/agent_parity_bridge.hpp"
#include "../bridge/calc_quick_panel.hpp"
#include "../core/cudoc_v2/cudoc_v2.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using json = nlohmann::json;

struct CuadernuSessionHandle {
    CuadernU::Core::PuenteParidadAgente bridge;
    DocStudio::CalcBridge::CalcQuickPanelController calcPanel;
};

namespace {

char* DupCString(const std::string& s) {
    char* ptr = static_cast<char*>(std::malloc(s.size() + 1u));
    if (!ptr) return nullptr;
    std::memcpy(ptr, s.data(), s.size());
    ptr[s.size()] = '\0';
    return ptr;
}

uint8_t* DupBytes(const std::vector<std::uint8_t>& v) {
    if (v.empty()) return nullptr;
    auto* ptr = static_cast<uint8_t*>(std::malloc(v.size()));
    if (!ptr) return nullptr;
    std::memcpy(ptr, v.data(), v.size());
    return ptr;
}

} // namespace

extern "C" {

CuadernuSessionHandle* cu_session_create(void) {
    return new CuadernuSessionHandle();
}

void cu_session_destroy(CuadernuSessionHandle* h) {
    delete h;
}

void cu_string_free(char* utf8Str) {
    std::free(utf8Str);
}

void cu_buffer_free(uint8_t* buf) {
    std::free(buf);
}

char* cu_list_commands_json(CuadernuSessionHandle* h) {
    if (!h) return DupCString("[]");
    json arr = json::array();
    for (const auto& c : h->bridge.Comandos().Todos()) {
        if (c.madurez != CuadernU::Core::Madurez::Estable) continue;
        arr.push_back({
            { "id", c.id },
            { "nombre_es", c.nombreEs },
            { "nombre_en", c.nombreEn },
            { "categoria", c.categoria },
            { "atajo", c.atajo }
        });
    }
    return DupCString(arr.dump());
}

char* cu_execute_command_json(CuadernuSessionHandle* h, const char* commandIdUtf8, const char* argsJsonUtf8) {
    if (!h || !commandIdUtf8) return DupCString(R"({"ok":false,"mensaje":"handle o comando nulo"})");
    json args = json::object();
    if (argsJsonUtf8 && argsJsonUtf8[0] != '\0') {
        try { args = json::parse(argsJsonUtf8); } catch (...) {}
    }
    const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
    CuadernU::Core::ContextoComando ctx{ h->bridge.Sesion(), &h->bridge.Ajustes(), actor };
    const auto res = h->bridge.Comandos().Ejecutar(commandIdUtf8, ctx, args);
    return DupCString(json{
        { "ok", res.ok },
        { "comando_id", res.comandoId },
        { "mensaje", res.mensaje },
        { "datos", res.datos }
    }.dump());
}

char* cu_read_setting_json(CuadernuSessionHandle* h, const char* settingKeyUtf8) {
    if (!h || !settingKeyUtf8) return DupCString(R"({"ok":false})");
    const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
    const auto rd = h->bridge.Ajustes().Leer(h->bridge.Sesion(), settingKeyUtf8, actor);
    return DupCString(json{ { "ok", rd.ok }, { "valor", rd.valorActual }, { "mensaje", rd.mensaje } }.dump());
}

char* cu_write_setting_json(CuadernuSessionHandle* h, const char* settingKeyUtf8, const char* valueJsonUtf8) {
    if (!h || !settingKeyUtf8 || !valueJsonUtf8) return DupCString(R"({"ok":false})");
    json val;
    try { val = json::parse(valueJsonUtf8); } catch (...) { val = valueJsonUtf8; }
    const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
    const auto wr = h->bridge.Ajustes().Escribir(h->bridge.Sesion(), settingKeyUtf8, val, actor);
    return DupCString(json{ { "ok", wr.ok }, { "valor", wr.valorActual }, { "mensaje", wr.mensaje } }.dump());
}

int cu_session_serialize_cudoc_v2(CuadernuSessionHandle* h, uint8_t** outBuf, size_t* outLen) {
    if (!h || !outBuf || !outLen) return 0;
    *outBuf = nullptr;
    *outLen = 0;
    std::vector<std::uint8_t> bytes;
    if (!DocStudio::CudocV2Storage::SerializeToBytes(h->bridge.Sesion().doc, bytes)) return 0;
    *outBuf = DupBytes(bytes);
    *outLen = bytes.size();
    return (*outBuf != nullptr) ? 1 : 0;
}

int cu_session_load_cudoc_v2(CuadernuSessionHandle* h, const uint8_t* buf, size_t len) {
    if (!h || !buf || len == 0) return 0;
    return DocStudio::CudocV2Storage::DeserializeFromBytes(buf, len, h->bridge.Sesion().doc) ? 1 : 0;
}

int cu_migrate_tinta_bytes_to_cudoc_v2(const uint8_t* tintaBytes, size_t tintaLen, uint8_t** outV2Buf, size_t* outV2Len) {
    if (!tintaBytes || tintaLen == 0 || !outV2Buf || !outV2Len) return 0;
    *outV2Buf = nullptr;
    *outV2Len = 0;
    DocStudio::DocumentModel migrated;
    std::vector<std::uint8_t> v2Bytes;
    if (!DocStudio::CudocV2Storage::MigrateFromTintaBytes(tintaBytes, tintaLen, migrated, &v2Bytes)) return 0;
    *outV2Buf = DupBytes(v2Bytes);
    *outV2Len = v2Bytes.size();
    return (*outV2Buf != nullptr) ? 1 : 0;
}

int cu_calc_select_model(CuadernuSessionHandle* h, int modelIndex) {
    if (!h || modelIndex < 0 || modelIndex > 3) return 0;
    return h->calcPanel.SelectModel(static_cast<DocStudio::CalcBridge::CasioModel>(modelIndex)) ? 1 : 0;
}

char* cu_calc_evaluate_json(CuadernuSessionHandle* h, const char* exprUtf8) {
    if (!h || !exprUtf8) return DupCString(R"({"ok":false})");
    const bool ok = h->calcPanel.EvaluateExpression(exprUtf8);
    const auto& slot = h->calcPanel.ActiveSlot();
    return DupCString(json{
        { "ok", ok },
        { "modelo", slot.session.modelIdUtf8 },
        { "resultado", slot.lastResultUtf8 },
        { "latex", slot.lastLatexUtf8 }
    }.dump());
}

char* cu_crdt_export_ops_json(CuadernuSessionHandle* h) {
    if (!h) return DupCString("[]");
    const auto ops = h->bridge.Sesion().crdtReplica.ExportDeltaSince({});
    return DupCString(DocStudio::CrdtSync::CrdtNotebookReplica::SerializeOpsJson(ops).dump());
}

int cu_crdt_merge_ops_json(CuadernuSessionHandle* h, const char* opsJsonArrayUtf8) {
    if (!h || !opsJsonArrayUtf8) return -1;
    try {
        const auto arr = json::parse(opsJsonArrayUtf8);
        const auto ops = DocStudio::CrdtSync::CrdtNotebookReplica::DeserializeOpsJson(arr);
        return static_cast<int>(h->bridge.Sesion().crdtReplica.MergeRemoteOps(ops));
    } catch (...) {
        return -1;
    }
}

} // extern "C"
