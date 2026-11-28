#pragma once

#include "audio_timeline.hpp"
#include "document_model.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

struct sqlite3;

namespace DocStudio {

struct GlobalSearchHit {
    std::string docUuid;
    std::string docPathUtf8;
    std::string docTitleUtf8;
    int pageIndex0 = -1;       // -1 for canvas or document-level audio/metadata
    std::uint64_t objectId = 0;
    std::string sourceKindUtf8; // "typed" | "pdf" | "handwriting" | "audio" | "ocr" | "title"
    std::string snippetUtf8;
    double bm25Score = 0.0;
};

struct GlobalFtsStats {
    bool isOpen = false;
    std::size_t indexedDocuments = 0;
    std::size_t indexedEntries = 0;
    std::size_t handwritingEntries = 0;
    std::size_t pdfEntries = 0;
    std::size_t audioEntries = 0;
    std::size_t ocrEntries = 0;
};

// Persistent cross-notebook full-text search index backed by SQLite FTS5 (unicode61 + remove_diacritics 2).
// Indexes typed text, PDF text, background HTR handwriting, audio transcripts, and image OCR
// across ALL notebooks on disk — including closed notebooks.
class GlobalFtsIndex {
public:
    GlobalFtsIndex() = default;
    ~GlobalFtsIndex() { Close(); }

    GlobalFtsIndex(const GlobalFtsIndex&) = delete;
    GlobalFtsIndex& operator=(const GlobalFtsIndex&) = delete;

    bool Open(const std::wstring& dbPath, std::string* outErr = nullptr);
    void Close();
    bool IsOpen() const noexcept { return db_ != nullptr; }

    // Indexes an in-memory DocumentModel (plus optional AudioTimelineSession transcript)
    bool IndexDocument(
        const DocumentModel& doc,
        const std::string& docPathUtf8,
        const AudioTimelineSession* optionalAudio = nullptr,
        std::string* outErr = nullptr);

    // Indexes a closed .cudoc (v1 or v2) file directly from disk without opening it in the editor.
    // Skips re-indexing unchanged files automatically based on file size + mtime.
    bool IndexCudocFile(
        const std::filesystem::path& cudocPath,
        bool forceReindex = false,
        std::string* outErr = nullptr);

    // Scans a library folder recursively for .cudoc files, indexing new/modified notebooks and
    // pruning deleted files.
    std::size_t SyncLibraryDirectory(
        const std::filesystem::path& libraryDir,
        std::string* outErr = nullptr);

    bool RemoveDocumentByPath(const std::string& docPathUtf8, std::string* outErr = nullptr);

    // Full-text query supporting FTS5 prefix matching, phrases, Spanish/English diacritic folding,
    // and optional sourceKind filter ("typed", "pdf", "handwriting", "audio", "ocr").
    std::vector<GlobalSearchHit> Search(
        const std::string& queryUtf8,
        std::size_t limit = 50,
        const std::string& sourceKindFilter = "") const;

    GlobalFtsStats Stats() const;

private:
    sqlite3* db_ = nullptr;
    mutable std::mutex mtx_;

    bool ExecSqlLocked(const char* sql, std::string* outErr) const;
    bool IndexDocumentLocked(
        const DocumentModel& doc,
        const std::string& docPathUtf8,
        std::int64_t mtimeTicks,
        std::int64_t fileSizeBytes,
        const AudioTimelineSession* optionalAudio,
        std::string* outErr);
};

} // namespace DocStudio
