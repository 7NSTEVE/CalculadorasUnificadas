#include "global_fts_index.hpp"
#include "cudoc_storage.hpp"
#include "cudoc_v2/cudoc_v2.hpp"
#include "utf_conv.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <sstream>

namespace DocStudio {

namespace {

namespace fs = std::filesystem;

std::string NormalizeQueryForFts5(const std::string& raw) {
    // Convert plain user words into safe quoted FTS5 prefix tokens so symbols like '+', ':', '/', '-'
    // never cause an FTS5 syntax error while keeping multi-word AND semantics and prefix matching.
    std::vector<std::string> tokens;
    std::string cur;
    for (unsigned char ch : raw) {
        if (ch < 0x20u || std::isspace(ch) || ch == '"' || ch == '\'' || ch == '(' || ch == ')' || ch == '*' || ch == '^') {
            if (!cur.empty()) {
                tokens.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(static_cast<char>(ch));
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));
    if (tokens.empty()) return {};

    std::ostringstream oss;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i > 0) oss << " AND ";
        oss << '"' << tokens[i] << "\"*";
    }
    return oss.str();
}

std::int64_t FileTimeToTicks(const fs::file_time_type& ft) noexcept {
    return static_cast<std::int64_t>(ft.time_since_epoch().count());
}

} // namespace

bool GlobalFtsIndex::Open(const std::wstring& dbPath, std::string* outErr) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }

    const fs::path p(dbPath);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }

    const std::string utf8Path = WideToUtf8(dbPath);
    const int rc = sqlite3_open_v2(utf8Path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK || !db_) {
        if (outErr) *outErr = db_ ? sqlite3_errmsg(db_) : "sqlite3_open_v2 fallo.";
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }

    // Verify existing DB is not corrupt before creating schema
    sqlite3_stmt* chk = nullptr;
    if (sqlite3_prepare_v2(db_, "PRAGMA quick_check;", -1, &chk, nullptr) != SQLITE_OK) {
        if (outErr) *outErr = std::string("Base de datos FTS5 corrupta o invalida: ") + sqlite3_errmsg(db_);
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }
    bool integrityOk = false;
    if (sqlite3_step(chk) == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(chk, 0);
        integrityOk = (txt != nullptr && std::string(reinterpret_cast<const char*>(txt)) == "ok");
    }
    sqlite3_finalize(chk);
    if (!integrityOk) {
        if (outErr) *outErr = "PRAGMA quick_check fallo en la base SQLite FTS5.";
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }

    static constexpr const char* kSchemaSql = R"SQL(
        PRAGMA journal_mode = WAL;
        PRAGMA synchronous = NORMAL;
        CREATE TABLE IF NOT EXISTS indexed_docs (
            doc_path TEXT PRIMARY KEY,
            doc_uuid TEXT NOT NULL,
            doc_title TEXT NOT NULL,
            mtime_ticks INTEGER NOT NULL DEFAULT 0,
            file_size INTEGER NOT NULL DEFAULT 0
        );
        CREATE VIRTUAL TABLE IF NOT EXISTS fts_entries USING fts5(
            doc_uuid UNINDEXED,
            doc_path UNINDEXED,
            doc_title,
            page_index UNINDEXED,
            object_id UNINDEXED,
            source_kind,
            content,
            tokenize='unicode61 remove_diacritics 2'
        );
    )SQL";

    if (!ExecSqlLocked(kSchemaSql, outErr)) {
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }
    return true;
}

void GlobalFtsIndex::Close() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool GlobalFtsIndex::ExecSqlLocked(const char* sql, std::string* outErr) const {
    if (!db_) return false;
    char* errMsg = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        if (outErr) *outErr = errMsg ? errMsg : sqlite3_errmsg(db_);
        if (errMsg) sqlite3_free(errMsg);
        return false;
    }
    return true;
}

bool GlobalFtsIndex::IndexDocument(
    const DocumentModel& doc,
    const std::string& docPathUtf8,
    const AudioTimelineSession* optionalAudio,
    std::string* outErr)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (!db_) {
        if (outErr) *outErr = "Indice global FTS5 no abierto.";
        return false;
    }
    std::int64_t mtimeTicks = 0;
    std::int64_t fileSize = 0;
    std::error_code ec;
    const fs::path p(Utf8ToWide(docPathUtf8));
    if (!docPathUtf8.empty() && fs::exists(p, ec)) {
        fileSize = static_cast<std::int64_t>(fs::file_size(p, ec));
        mtimeTicks = FileTimeToTicks(fs::last_write_time(p, ec));
    }
    return IndexDocumentLocked(doc, docPathUtf8, mtimeTicks, fileSize, optionalAudio, outErr);
}

bool GlobalFtsIndex::IndexDocumentLocked(
    const DocumentModel& doc,
    const std::string& docPathUtf8,
    std::int64_t mtimeTicks,
    std::int64_t fileSizeBytes,
    const AudioTimelineSession* optionalAudio,
    std::string* outErr)
{
    if (!ExecSqlLocked("BEGIN IMMEDIATE;", outErr)) return false;

    const std::string effectivePath = docPathUtf8.empty() ? ("memory://" + doc.DocumentUuid()) : docPathUtf8;

    // Clear previous entries for this document path
    {
        sqlite3_stmt* delFts = nullptr;
        if (sqlite3_prepare_v2(db_, "DELETE FROM fts_entries WHERE doc_path = ?1;", -1, &delFts, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(delFts, 1, effectivePath.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(delFts);
            sqlite3_finalize(delFts);
        }
    }

    // Upsert metadata row
    {
        sqlite3_stmt* up = nullptr;
        const char* sql = "INSERT OR REPLACE INTO indexed_docs(doc_path, doc_uuid, doc_title, mtime_ticks, file_size) VALUES(?1, ?2, ?3, ?4, ?5);";
        if (sqlite3_prepare_v2(db_, sql, -1, &up, nullptr) != SQLITE_OK) {
            ExecSqlLocked("ROLLBACK;", nullptr);
            if (outErr) *outErr = sqlite3_errmsg(db_);
            return false;
        }
        sqlite3_bind_text(up, 1, effectivePath.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(up, 2, doc.DocumentUuid().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(up, 3, doc.Title().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(up, 4, mtimeTicks);
        sqlite3_bind_int64(up, 5, fileSizeBytes);
        const int rc = sqlite3_step(up);
        sqlite3_finalize(up);
        if (rc != SQLITE_DONE) {
            ExecSqlLocked("ROLLBACK;", nullptr);
            if (outErr) *outErr = sqlite3_errmsg(db_);
            return false;
        }
    }

    sqlite3_stmt* ins = nullptr;
    const char* insSql =
        "INSERT INTO fts_entries(doc_uuid, doc_path, doc_title, page_index, object_id, source_kind, content) "
        "VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7);";
    if (sqlite3_prepare_v2(db_, insSql, -1, &ins, nullptr) != SQLITE_OK) {
        ExecSqlLocked("ROLLBACK;", nullptr);
        if (outErr) *outErr = sqlite3_errmsg(db_);
        return false;
    }

    auto emit = [&](int pageIdx, std::uint64_t objId, const char* kind, const std::string& text) {
        if (text.empty()) return;
        sqlite3_reset(ins);
        sqlite3_clear_bindings(ins);
        sqlite3_bind_text(ins, 1, doc.DocumentUuid().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, effectivePath.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 3, doc.Title().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 4, pageIdx);
        sqlite3_bind_int64(ins, 5, static_cast<sqlite3_int64>(objId));
        sqlite3_bind_text(ins, 6, kind, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 7, text.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(ins);
    };

    // 1. Document title
    emit(-1, 0, "title", doc.Title());

    auto indexObject = [&](int pageIdx, const AnnotationObject& o) {
        if (!o.textUtf8.empty()) emit(pageIdx, o.id, "typed", o.textUtf8);
        if (!o.formulaExprUtf8.empty()) {
            std::string mathText = o.formulaExprUtf8;
            if (!o.evaluatedResultUtf8.empty()) mathText += " = " + o.evaluatedResultUtf8;
            emit(pageIdx, o.id, "typed", mathText);
        }
        if (!o.tableJsonUtf8.empty()) emit(pageIdx, o.id, "typed", o.tableJsonUtf8);
        if (!o.linkTitleUtf8.empty() || !o.linkDescriptionUtf8.empty()) {
            emit(pageIdx, o.id, "typed", o.linkTitleUtf8 + " " + o.linkDescriptionUtf8);
        }
        if (!o.htrRecognizedTextUtf8.empty()) {
            emit(pageIdx, o.id, "handwriting", o.htrRecognizedTextUtf8);
        }
        if (!o.printoutTextUtf8.empty()) {
            emit(pageIdx, o.id, o.printoutTextFromOcr ? "ocr" : "pdf", o.printoutTextUtf8);
        }
        if (!o.captionUtf8.empty()) {
            emit(pageIdx, o.id, (o.kind == ObjectKind::Image) ? "ocr" : "typed", o.captionUtf8);
        }
    };

    // 2. Paginated pages: PDF text, OCR text, page title & objects (typed + HTR + printout + image OCR)
    for (std::size_t pi = 0; pi < doc.Pages().size(); ++pi) {
        const auto& pg = doc.Pages()[pi];
        const int pIdx = static_cast<int>(pi);
        if (!pg.pageTitleUtf8.empty()) emit(pIdx, 0, "typed", pg.pageTitleUtf8);
        if (!pg.extractedTextUtf8.empty()) emit(pIdx, 0, "pdf", pg.extractedTextUtf8);
        if (!pg.ocrTextUtf8.empty()) emit(pIdx, 0, "ocr", pg.ocrTextUtf8);
        for (const auto& obj : pg.objects) indexObject(pIdx, obj);
    }

    // 3. Infinite canvas objects
    for (const auto& obj : doc.CanvasObjects()) {
        indexObject(-1, obj);
    }

    // 4. Audio transcripts & bookmarks (either live session or persisted extension payload)
    if (optionalAudio) {
        for (const auto& bm : optionalAudio->Bookmarks()) {
            if (!bm.labelUtf8.empty()) emit(-1, 0, "audio", bm.labelUtf8);
        }
        for (const auto& seg : optionalAudio->TranscribeOffline()) {
            if (!seg.textUtf8.empty()) emit(-1, 0, "audio", seg.textUtf8);
        }
    }
    if (const std::string* audioExt = doc.FindExtensionPayload("audio_transcript.txt")) {
        if (!audioExt->empty()) emit(-1, 0, "audio", *audioExt);
    }
    if (const std::string* ocrExt = doc.FindExtensionPayload("image_ocr.txt")) {
        if (!ocrExt->empty()) emit(-1, 0, "ocr", *ocrExt);
    }

    sqlite3_finalize(ins);
    return ExecSqlLocked("COMMIT;", outErr);
}

bool GlobalFtsIndex::IndexCudocFile(
    const fs::path& cudocPath,
    bool forceReindex,
    std::string* outErr)
{
    std::error_code ec;
    if (!fs::exists(cudocPath, ec) || !fs::is_regular_file(cudocPath, ec)) {
        if (outErr) *outErr = "Archivo .cudoc no existe.";
        return false;
    }
    const std::string pathUtf8 = WideToUtf8(cudocPath.wstring());
    const std::int64_t fSize = static_cast<std::int64_t>(fs::file_size(cudocPath, ec));
    const std::int64_t mtime = FileTimeToTicks(fs::last_write_time(cudocPath, ec));

    std::lock_guard<std::mutex> lk(mtx_);
    if (!db_) {
        if (outErr) *outErr = "Indice global FTS5 no abierto.";
        return false;
    }

    if (!forceReindex) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT mtime_ticks, file_size FROM indexed_docs WHERE doc_path = ?1;", -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, pathUtf8.c_str(), -1, SQLITE_TRANSIENT);
            bool unchanged = false;
            if (sqlite3_step(st) == SQLITE_ROW) {
                const std::int64_t oldMtime = sqlite3_column_int64(st, 0);
                const std::int64_t oldSize = sqlite3_column_int64(st, 1);
                unchanged = (oldMtime == mtime && oldSize == fSize);
            }
            sqlite3_finalize(st);
            if (unchanged) return true;
        }
    }

    DocumentModel doc;
    if (!CudocStorage::LoadFromFile(cudocPath.wstring(), doc, outErr)) {
        return false;
    }
    return IndexDocumentLocked(doc, pathUtf8, mtime, fSize, nullptr, outErr);
}

std::size_t GlobalFtsIndex::SyncLibraryDirectory(const fs::path& libraryDir, std::string* outErr) {
    std::error_code ec;
    if (!fs::exists(libraryDir, ec) || !fs::is_directory(libraryDir, ec)) return 0;

    std::set<std::string> seenPaths;
    std::size_t indexedCount = 0;

    for (const auto& entry : fs::recursive_directory_iterator(libraryDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".cudoc") continue;

        const std::string pUtf8 = WideToUtf8(entry.path().wstring());
        seenPaths.insert(pUtf8);
        if (IndexCudocFile(entry.path(), false, outErr)) {
            ++indexedCount;
        }
    }

    // Prune deleted files under libraryDir
    const std::string dirPrefix = WideToUtf8(libraryDir.wstring());
    std::vector<std::string> toRemove;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (db_) {
            sqlite3_stmt* st = nullptr;
            if (sqlite3_prepare_v2(db_, "SELECT doc_path FROM indexed_docs;", -1, &st, nullptr) == SQLITE_OK) {
                while (sqlite3_step(st) == SQLITE_ROW) {
                    const unsigned char* col = sqlite3_column_text(st, 0);
                    if (!col) continue;
                    const std::string p(reinterpret_cast<const char*>(col));
                    if (p.rfind(dirPrefix, 0) == 0 && seenPaths.find(p) == seenPaths.end()) {
                        toRemove.push_back(p);
                    }
                }
                sqlite3_finalize(st);
            }
        }
    }
    for (const auto& dead : toRemove) {
        (void)RemoveDocumentByPath(dead, nullptr);
    }
    return indexedCount;
}

bool GlobalFtsIndex::RemoveDocumentByPath(const std::string& docPathUtf8, std::string* outErr) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!db_) return false;
    if (!ExecSqlLocked("BEGIN IMMEDIATE;", outErr)) return false;

    auto delWhere = [&](const char* sql) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, docPathUtf8.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(st);
            sqlite3_finalize(st);
        }
    };
    delWhere("DELETE FROM fts_entries WHERE doc_path = ?1;");
    delWhere("DELETE FROM indexed_docs WHERE doc_path = ?1;");
    return ExecSqlLocked("COMMIT;", outErr);
}

std::vector<GlobalSearchHit> GlobalFtsIndex::Search(
    const std::string& queryUtf8,
    std::size_t limit,
    const std::string& sourceKindFilter) const
{
    std::vector<GlobalSearchHit> out;
    const std::string ftsQuery = NormalizeQueryForFts5(queryUtf8);
    if (ftsQuery.empty()) return out;

    std::lock_guard<std::mutex> lk(mtx_);
    if (!db_) return out;

    const char* sql = sourceKindFilter.empty()
        ? "SELECT doc_uuid, doc_path, doc_title, page_index, object_id, source_kind, "
          "snippet(fts_entries, 6, '[', ']', '...', 18), bm25(fts_entries) "
          "FROM fts_entries WHERE fts_entries MATCH ?1 ORDER BY bm25(fts_entries) LIMIT ?2;"
        : "SELECT doc_uuid, doc_path, doc_title, page_index, object_id, source_kind, "
          "snippet(fts_entries, 6, '[', ']', '...', 18), bm25(fts_entries) "
          "FROM fts_entries WHERE fts_entries MATCH ?1 AND source_kind = ?3 ORDER BY bm25(fts_entries) LIMIT ?2;";

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return out;

    sqlite3_bind_text(st, 1, ftsQuery.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, static_cast<int>(std::clamp<std::size_t>(limit, 1u, 500u)));
    if (!sourceKindFilter.empty()) {
        sqlite3_bind_text(st, 3, sourceKindFilter.c_str(), -1, SQLITE_TRANSIENT);
    }

    auto colStr = [&](int c) -> std::string {
        const unsigned char* t = sqlite3_column_text(st, c);
        return t ? std::string(reinterpret_cast<const char*>(t)) : std::string();
    };

    while (sqlite3_step(st) == SQLITE_ROW) {
        GlobalSearchHit hit{};
        hit.docUuid = colStr(0);
        hit.docPathUtf8 = colStr(1);
        hit.docTitleUtf8 = colStr(2);
        hit.pageIndex0 = sqlite3_column_int(st, 3);
        hit.objectId = static_cast<std::uint64_t>(sqlite3_column_int64(st, 4));
        hit.sourceKindUtf8 = colStr(5);
        hit.snippetUtf8 = colStr(6);
        hit.bm25Score = sqlite3_column_double(st, 7);
        out.push_back(std::move(hit));
    }
    sqlite3_finalize(st);
    return out;
}

GlobalFtsStats GlobalFtsIndex::Stats() const {
    GlobalFtsStats s{};
    std::lock_guard<std::mutex> lk(mtx_);
    if (!db_) return s;
    s.isOpen = true;

    auto countSql = [&](const char* sql) -> std::size_t {
        sqlite3_stmt* st = nullptr;
        std::size_t n = 0;
        if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) n = static_cast<std::size_t>(sqlite3_column_int64(st, 0));
            sqlite3_finalize(st);
        }
        return n;
    };

    s.indexedDocuments = countSql("SELECT COUNT(*) FROM indexed_docs;");
    s.indexedEntries = countSql("SELECT COUNT(*) FROM fts_entries;");
    s.handwritingEntries = countSql("SELECT COUNT(*) FROM fts_entries WHERE source_kind = 'handwriting';");
    s.pdfEntries = countSql("SELECT COUNT(*) FROM fts_entries WHERE source_kind = 'pdf';");
    s.audioEntries = countSql("SELECT COUNT(*) FROM fts_entries WHERE source_kind = 'audio';");
    s.ocrEntries = countSql("SELECT COUNT(*) FROM fts_entries WHERE source_kind = 'ocr';");
    return s;
}

} // namespace DocStudio
