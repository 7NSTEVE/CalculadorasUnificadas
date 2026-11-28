#pragma once

#include "../document_model.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio {

// Chunk types inside the binary .cudoc v2 container ("CUDOC2\0\0").
enum class CudocV2ChunkType : std::uint32_t {
    Manifest = 1,
    Page = 2,
    Canvas = 3,
    Blob = 4,
    Extension = 5,
    CrdtOpLog = 6,
    Meta = 7
};

struct CudocV2SaveStats {
    bool incrementalUsed = false;
    std::uint64_t generation = 0;
    std::size_t chunksTotal = 0;
    std::size_t chunksWritten = 0;
    std::size_t chunksReused = 0;
    std::size_t blobsDeduplicated = 0;
    std::uint64_t bytesAppended = 0;
    std::uint64_t finalFileBytes = 0;
    double elapsedMs = 0.0;
};

struct CudocV2Inspection {
    bool valid = false;
    std::uint32_t version = 0;
    std::uint64_t generation = 0;
    std::uint64_t contentLength = 0;
    std::size_t chunkCount = 0;
    std::size_t pageChunkCount = 0;
    std::size_t blobChunkCount = 0;
    std::size_t deadBytesEstimate = 0;
    std::string errorUtf8;
};

// .cudoc v2: Unified chunked incremental document container shared by Windows, iPad & Android.
// Features:
//  - Append-only incremental saves: editing 1 page writes only the dirty page chunk + manifest +
//    directory trailer and commits atomically via the 64-byte CRC-protected superblock.
//  - Content-addressed SHA-256 binary blob store: full-resolution whiteboard photos, PDFs and audio
//    are stored once without lossy recompression and deduplicated automatically across pages.
//  - 64-bit double page geometry with independent Fixed/Infinite axes, non-destructive crop,
//    rotation, and local-space ink anchoring.
//  - CRDT-ready append-only operation log chunk for offline-first sync & live collaboration.
//  - Lossless automatic migration from .cudoc v1 (ZIP) and .tinta (iPad binary v5).
class CudocV2Storage {
public:
    static constexpr std::uint32_t kFormatVersion = 2u;
    static constexpr std::size_t kSuperblockBytes = 64u;
    static constexpr const char kMagic[8] = { 'C', 'U', 'D', 'O', 'C', '2', '\0', '\0' };

    static bool IsCudocV2Buffer(const std::uint8_t* bytes, std::size_t size) noexcept;
    static bool IsCudocV2File(const std::wstring& path);

    static std::string ComputeSha256Hex(const std::uint8_t* data, std::size_t len);
    static std::uint32_t ComputeCrc32(const std::uint8_t* data, std::size_t len) noexcept;

    // Full in-memory serialization / deserialization (portable bytes, cross-platform)
    static bool SerializeToBytes(
        const DocumentModel& doc,
        std::vector<std::uint8_t>& outBytes,
        CudocV2SaveStats* outStats = nullptr,
        std::string* outErr = nullptr);

    static bool DeserializeFromBytes(
        const std::uint8_t* bytes,
        std::size_t size,
        DocumentModel& outDoc,
        std::string* outErr = nullptr);

    // Incremental disk save: if `path` already holds a valid .cudoc v2 container, reuses all
    // unchanged page/blob/extension chunks by SHA-256 and appends only dirty chunks + new directory.
    static bool SaveIncremental(
        const std::wstring& path,
        DocumentModel& doc,
        CudocV2SaveStats* outStats = nullptr,
        std::string* outErr = nullptr);

    // Rewrites container cleanly to reclaim superseded dead chunk space while keeping all live chunks.
    static bool CompactFile(
        const std::wstring& path,
        CudocV2SaveStats* outStats = nullptr,
        std::string* outErr = nullptr);

    static bool LoadFromFile(
        const std::wstring& path,
        DocumentModel& outDoc,
        std::string* outErr = nullptr);

    static CudocV2Inspection InspectFile(const std::wstring& path);
    static CudocV2Inspection InspectBytes(const std::uint8_t* bytes, std::size_t size);

    // Lossless migration helpers (.cudoc v1 -> v2 and .tinta -> v2)
    static bool MigrateFromV1Bytes(
        const std::uint8_t* v1Bytes,
        std::size_t v1Size,
        DocumentModel& outDoc,
        std::vector<std::uint8_t>* outV2Bytes = nullptr,
        std::string* outErr = nullptr);

    static bool MigrateFromTintaBytes(
        const std::uint8_t* tintaBytes,
        std::size_t tintaSize,
        DocumentModel& outDoc,
        std::vector<std::uint8_t>* outV2Bytes = nullptr,
        std::string* outErr = nullptr);

    static bool MigrateFileToV2(
        const std::wstring& inputPath,
        const std::wstring& outputV2Path,
        DocumentModel* outDoc = nullptr,
        CudocV2SaveStats* outStats = nullptr,
        std::string* outErr = nullptr);
};

} // namespace DocStudio
