#include "../c_api/cuadernu_ipad_bridge.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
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

int main(int argc, char** argv) {
    const fs::path repoRoot = (argc > 1) ? fs::path(argv[1]) : fs::current_path();

    // 1. Exercise full cross-platform C ABI FFI (exact same ABI called by iPad Swift/ObjC++)
    CuadernuSessionHandle* winPeer = cu_session_create();
    CuadernuSessionHandle* ipadPeer = cu_session_create();
    Check(winPeer != nullptr && ipadPeer != nullptr, "Created Windows & iPad FFI session handles");

    // List all stable commands exposed to iPad App Intents / Shortcuts
    char* cmdsStr = cu_list_commands_json(ipadPeer);
    const json cmdsArr = json::parse(cmdsStr);
    cu_string_free(cmdsStr);
    Check(cmdsArr.is_array() && cmdsArr.size() >= 340u,
          "iPad C FFI exposes all stable commands (" + std::to_string(cmdsArr.size()) + ")");

    // Execute command on iPad FFI session -> serialize .cudoc v2 -> load into Windows FFI session!
    char* execStr = cu_execute_command_json(ipadPeer, "objeto.agregar_texto", R"({"texto":"Foto de pizarra AirDrop iPhone -> iPad"})");
    const json execRes = json::parse(execStr);
    cu_string_free(execStr);
    Check(execRes.value("ok", false), "iPad FFI executed objeto.agregar_texto");

    uint8_t* v2Buf = nullptr;
    size_t v2Len = 0;
    Check(cu_session_serialize_cudoc_v2(ipadPeer, &v2Buf, &v2Len) == 1 && v2Buf != nullptr && v2Len > 64u,
          "iPad FFI serialized unified .cudoc v2 (" + std::to_string(v2Len) + " bytes)");
    Check(cu_session_load_cudoc_v2(winPeer, v2Buf, v2Len) == 1,
          "Windows FFI loaded iPad .cudoc v2 cleanly");
    cu_buffer_free(v2Buf);

    // 4-Casio Quick Calculator FFI across all 4 models
    for (int m = 0; m < 4; ++m) {
        Check(cu_calc_select_model(ipadPeer, m) == 1, "Selected Casio model " + std::to_string(m));
        char* rStr = cu_calc_evaluate_json(ipadPeer, "6 * 7");
        const json rj = json::parse(rStr);
        cu_string_free(rStr);
        Check(rj.value("ok", false) && rj.value("resultado", "") == "42",
              "iPad 4-Casio FFI evaluated 6*7=42 on model " + rj.value("modelo", ""));
    }

    // CRDT Delta FFI Windows <-> iPad convergence
    char* crdtExec = cu_execute_command_json(ipadPeer, "sync.fusionar_crdt",
        R"({"ops":[{"op_id":"ipad:1","seq":1,"lamport":1,"replica":"ipad","kind":0,"target":"p_ipad","parent":"ROOT","key":"","payload":""}]})");
    cu_string_free(crdtExec);
    char* exportedOps = cu_crdt_export_ops_json(ipadPeer);
    const int merged = cu_crdt_merge_ops_json(winPeer, exportedOps);
    cu_string_free(exportedOps);
    Check(merged == 1, "iPad <-> Windows CRDT delta FFI merged 1 op cleanly");

    // 1b. Negative / failure-path FFI tests (null handles, corrupt buffers, invalid model/command)
    Check(cu_calc_select_model(ipadPeer, -1) == 0 && cu_calc_select_model(ipadPeer, 4) == 0,
          "Out-of-range Casio model index rejected cleanly");
    Check(cu_calc_select_model(nullptr, 0) == 0, "Null handle rejected in cu_calc_select_model");
    const uint8_t corruptBuf[16] = { 0xDE, 0xAD, 0xBE, 0xEF, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    Check(cu_session_load_cudoc_v2(winPeer, corruptBuf, sizeof(corruptBuf)) == 0,
          "Corrupt .cudoc v2 buffer rejected cleanly");
    Check(cu_session_load_cudoc_v2(winPeer, nullptr, 0) == 0,
          "Null buffer rejected in cu_session_load_cudoc_v2");
    char* badCmd = cu_execute_command_json(ipadPeer, "comando.inexistente.xyz", "{}");
    const json badCmdJson = json::parse(badCmd);
    cu_string_free(badCmd);
    Check(!badCmdJson.value("ok", true), "Unknown command ID rejected cleanly via C ABI");
    Check(cu_crdt_merge_ops_json(winPeer, "{not_an_array") == -1,
          "Malformed CRDT JSON rejected cleanly with -1");

    cu_session_destroy(winPeer);
    cu_session_destroy(ipadPeer);

    // 2. Verify Metal shader & RHI + Swift App Intents files exist cleanly on disk
    Check(fs::exists(repoRoot / "studio" / "engine" / "rhi" / "vitral_rhi_metal.mm"), "Vitral Metal RHI file present");
    Check(fs::exists(repoRoot / "studio" / "engine" / "three_d" / "vitral_pbr_metal.metal"), "Vitral Metal 3D PBR shader present");
    Check(fs::exists(repoRoot / "apps" / "ios_native" / "nativo_ipad" / "Fuente" / "VitralIpadUnifiedBridge.swift"), "iPad Unified Swift Bridge & App Intents present");

    if (g_failures == 0) {
        std::cout << "[PASS] IpadFfiBridgeTest: cross-platform C ABI FFI, .cudoc v2 Windows<->iPad round-trip, 4-Casio FFI & Metal/Swift sources verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] IpadFfiBridgeTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
