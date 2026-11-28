#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// Phase 6: Cross-Platform C ABI FFI for iPadOS (Swift/ObjC++) & Android (JNI)
// Zero Win32 dependencies in the ABI contract. Powers:
//   - Unified .cudoc v2 persistence + lossless .tinta -> .cudoc v2 migration
//   - 100% RegistroComandos & RegistroAjustes parity (App Intents / Shortcuts)
//   - 4-Casio Quick Calculator engine
//   - Offline-first CRDT delta sync between Windows and iPad
// ============================================================================

typedef struct CuadernuSessionHandle CuadernuSessionHandle;

CuadernuSessionHandle* cu_session_create(void);
void cu_session_destroy(CuadernuSessionHandle* h);
void cu_string_free(char* utf8Str);

// Full Persona-Agent Command & Settings Parity (JSON in -> JSON out, caller frees with cu_string_free)
char* cu_list_commands_json(CuadernuSessionHandle* h);
char* cu_execute_command_json(CuadernuSessionHandle* h, const char* commandIdUtf8, const char* argsJsonUtf8);
char* cu_read_setting_json(CuadernuSessionHandle* h, const char* settingKeyUtf8);
char* cu_write_setting_json(CuadernuSessionHandle* h, const char* settingKeyUtf8, const char* valueJsonUtf8);

// Unified .cudoc v2 serialization & .tinta -> .cudoc v2 lossless migration
int cu_session_serialize_cudoc_v2(CuadernuSessionHandle* h, uint8_t** outBuf, size_t* outLen);
int cu_session_load_cudoc_v2(CuadernuSessionHandle* h, const uint8_t* buf, size_t len);
int cu_migrate_tinta_bytes_to_cudoc_v2(const uint8_t* tintaBytes, size_t tintaLen, uint8_t** outV2Buf, size_t* outV2Len);
void cu_buffer_free(uint8_t* buf);

// Quick-Access 4-Casio Calculator FFI (0=fx-570LA X, 1=fx-570VN PLUS, 2=fx-CG50, 3=fx-991CW)
int cu_calc_select_model(CuadernuSessionHandle* h, int modelIndex);
char* cu_calc_evaluate_json(CuadernuSessionHandle* h, const char* exprUtf8);

// Offline-First CRDT Sync FFI (Windows <-> iPad lossless convergence)
char* cu_crdt_export_ops_json(CuadernuSessionHandle* h);
int cu_crdt_merge_ops_json(CuadernuSessionHandle* h, const char* opsJsonArrayUtf8);

#ifdef __cplusplus
}
#endif
