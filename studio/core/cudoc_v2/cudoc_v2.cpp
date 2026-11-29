#include "cudoc_v2.hpp"
#include "../cudoc_storage.hpp"
#include "../utf_conv.hpp"
#include "../../tinta_core/archivo.h"
#include "../../tinta_core/documento.h"

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace DocStudio {

namespace {

using json = nlohmann::json;

#pragma pack(push, 1)
struct SuperblockV2 {
    char magic[8];
    std::uint32_t version;
    std::uint32_t flags;
    std::uint64_t directoryOffset;
    std::uint64_t directoryLength;
    std::uint64_t generation;
    std::uint64_t contentLength;
    std::uint32_t directoryCrc32;
    std::uint32_t headerCrc32;
    std::uint64_t reserved;
};

struct ChunkFrameHeader {
    char magic[4];           // "CHNK"
    std::uint32_t chunkType;
    std::uint32_t uncompressedLen;
    std::uint32_t storedLen;
    std::uint32_t crc32;
    std::uint8_t compressed; // 0 = raw, 1 = zlib
    std::uint8_t pad[3];
    char sha256Hex[64];
    std::uint32_t keyLen;
};
#pragma pack(pop)

static_assert(sizeof(SuperblockV2) == CudocV2Storage::kSuperblockBytes, "SuperblockV2 must be exact 64 bytes");

struct DirectoryEntry {
    std::uint32_t type = 0;
    std::uint64_t offset = 0;
    std::uint64_t frameBytes = 0;
    std::uint32_t uncompressedLen = 0;
    std::uint32_t storedLen = 0;
    std::uint32_t crc32 = 0;
    bool compressed = false;
    std::string sha256;
};

struct LogicalChunk {
    std::string key;
    CudocV2ChunkType type = CudocV2ChunkType::Meta;
    std::vector<std::uint8_t> rawBytes;
    bool allowCompress = true;
    std::string sha256;
};

// Pure C++ fallback SHA-256 (used on non-Windows or if BCrypt fails)
std::string Sha256PureCpp(const std::uint8_t* data, std::size_t len) {
    static constexpr std::uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    std::uint32_t h[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    auto rotr = [](std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32u - n)); };

    const std::uint64_t bitLen = static_cast<std::uint64_t>(len) * 8ull;
    const std::size_t rem = (len + 9u) % 64u;
    const std::size_t padLen = (rem == 0u) ? 0u : (64u - rem);
    std::vector<std::uint8_t> msg(len + 1u + padLen + 8u, 0u);
    if (len > 0 && data) std::memcpy(msg.data(), data, len);
    msg[len] = 0x80u;
    for (int i = 0; i < 8; ++i) {
        msg[msg.size() - 8u + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((bitLen >> (56 - 8 * i)) & 0xFFu);
    }

    for (std::size_t off = 0; off < msg.size(); off += 64u) {
        std::uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            const std::size_t p = off + static_cast<std::size_t>(i) * 4u;
            w[i] = (static_cast<std::uint32_t>(msg[p]) << 24) |
                   (static_cast<std::uint32_t>(msg[p + 1]) << 16) |
                   (static_cast<std::uint32_t>(msg[p + 2]) << 8) |
                   static_cast<std::uint32_t>(msg[p + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    char hex[65]{};
    for (int i = 0; i < 8; ++i) {
        std::snprintf(hex + i * 8, 9, "%08x", h[i]);
    }
    return std::string(hex, 64);
}

bool CompressZlib(const std::vector<std::uint8_t>& in, std::vector<std::uint8_t>& out) {
    if (in.empty()) {
        out.clear();
        return true;
    }
    uLongf destLen = compressBound(static_cast<uLong>(in.size()));
    out.resize(destLen);
    const int zrc = compress2(out.data(), &destLen, in.data(), static_cast<uLong>(in.size()), Z_BEST_SPEED);
    if (zrc != Z_OK) {
        out.clear();
        return false;
    }
    out.resize(destLen);
    return true;
}

bool DecompressZlib(const std::uint8_t* src, std::size_t srcLen, std::size_t expectedLen, std::vector<std::uint8_t>& out) {
    if (expectedLen == 0) {
        out.clear();
        return true;
    }
    if (expectedLen > 256u * 1024u * 1024u) return false;
    out.resize(expectedLen);
    uLongf destLen = static_cast<uLongf>(expectedLen);
    const int zrc = uncompress(out.data(), &destLen, src, static_cast<uLong>(srcLen));
    if (zrc != Z_OK || destLen != expectedLen) {
        out.clear();
        return false;
    }
    return true;
}

bool LooksAlreadyCompressed(const std::vector<std::uint8_t>& bytes) noexcept {
    if (bytes.size() < 4u) return false;
    // PNG, JPEG, GIF, WEBP, ZIP/DOCX/PPTX, Ogg/Opus, MP4, PDF
    if (bytes[0] == 0x89u && bytes[1] == 0x50u && bytes[2] == 0x4Eu && bytes[3] == 0x47u) return true;
    if (bytes[0] == 0xFFu && bytes[1] == 0xD8u && bytes[2] == 0xFFu) return true;
    if (bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == '8') return true;
    if (bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 0x03u && bytes[3] == 0x04u) return true;
    if (bytes[0] == 'O' && bytes[1] == 'g' && bytes[2] == 'g' && bytes[3] == 'S') return true;
    if (bytes[0] == '%' && bytes[1] == 'P' && bytes[2] == 'D' && bytes[3] == 'F') return true;
    return false;
}

std::uint32_t ComputeSuperblockHeaderCrc(const SuperblockV2& sb) noexcept {
    SuperblockV2 tmp = sb;
    tmp.headerCrc32 = 0;
    return CudocV2Storage::ComputeCrc32(reinterpret_cast<const std::uint8_t*>(&tmp), sizeof(SuperblockV2));
}

bool ValidateSuperblock(const SuperblockV2& sb, std::uint64_t totalSize, std::string* outErr) {
    if (std::memcmp(sb.magic, CudocV2Storage::kMagic, 8) != 0) {
        if (outErr) *outErr = "Magic invalido (no es .cudoc v2).";
        return false;
    }
    if (sb.version != CudocV2Storage::kFormatVersion) {
        if (outErr) *outErr = "Version de .cudoc v2 no soportada: " + std::to_string(sb.version);
        return false;
    }
    const std::uint32_t expectedCrc = ComputeSuperblockHeaderCrc(sb);
    if (sb.headerCrc32 != expectedCrc) {
        if (outErr) *outErr = "CRC de cabecera .cudoc v2 corrupto.";
        return false;
    }
    if (sb.contentLength > totalSize || sb.contentLength < sizeof(SuperblockV2)) {
        if (outErr) *outErr = "Tamano de archivo .cudoc v2 truncado o invalido.";
        return false;
    }
    if (sb.directoryOffset < sizeof(SuperblockV2) ||
        sb.directoryLength == 0 ||
        sb.directoryOffset + sb.directoryLength > sb.contentLength) {
        if (outErr) *outErr = "Tabla de directorio .cudoc v2 fuera de limites.";
        return false;
    }
    return true;
}

bool ParseDirectoryBytes(
    const std::uint8_t* dirBytes,
    std::size_t dirLen,
    std::uint32_t expectedCrc,
    std::map<std::string, DirectoryEntry>& outDir,
    std::string* outErr)
{
    const std::uint32_t actualCrc = CudocV2Storage::ComputeCrc32(dirBytes, dirLen);
    if (actualCrc != expectedCrc) {
        if (outErr) *outErr = "CRC de directorio .cudoc v2 invalido.";
        return false;
    }
    try {
        const json dj = json::parse(dirBytes, dirBytes + dirLen);
        if (!dj.is_object() || !dj.contains("chunks") || !dj["chunks"].is_object()) {
            if (outErr) *outErr = "Estructura JSON de directorio .cudoc v2 invalida.";
            return false;
        }
        outDir.clear();
        for (auto it = dj["chunks"].begin(); it != dj["chunks"].end(); ++it) {
            const auto& ej = it.value();
            if (!ej.is_object()) continue;
            DirectoryEntry e{};
            e.type = ej.value("type", 0u);
            e.offset = ej.value("offset", std::uint64_t{ 0 });
            e.frameBytes = ej.value("frameBytes", std::uint64_t{ 0 });
            e.uncompressedLen = ej.value("uncompressedLen", 0u);
            e.storedLen = ej.value("storedLen", 0u);
            e.crc32 = ej.value("crc32", 0u);
            e.compressed = ej.value("compressed", false);
            e.sha256 = ej.value("sha256", "");
            outDir[it.key()] = std::move(e);
        }
        return true;
    } catch (const std::exception& ex) {
        if (outErr) *outErr = std::string("Error leyendo directorio .cudoc v2: ") + ex.what();
        return false;
    }
}

std::vector<std::uint8_t> SerializeDirectoryBytes(const std::map<std::string, DirectoryEntry>& dir) {
    json chunks = json::object();
    for (const auto& [k, e] : dir) {
        chunks[k] = {
            { "type", e.type },
            { "offset", e.offset },
            { "frameBytes", e.frameBytes },
            { "uncompressedLen", e.uncompressedLen },
            { "storedLen", e.storedLen },
            { "crc32", e.crc32 },
            { "compressed", e.compressed },
            { "sha256", e.sha256 }
        };
    }
    const json root = { { "version", 2 }, { "chunks", std::move(chunks) } };
    const std::string dumped = root.dump();
    return std::vector<std::uint8_t>(dumped.begin(), dumped.end());
}

void AppendChunkFrame(
    const LogicalChunk& chunk,
    std::uint64_t currentOffset,
    std::vector<std::uint8_t>& outBuf,
    DirectoryEntry& outEntry)
{
    std::vector<std::uint8_t> payload;
    bool useCompressed = false;
    if (chunk.allowCompress && chunk.rawBytes.size() >= 128u && !LooksAlreadyCompressed(chunk.rawBytes)) {
        std::vector<std::uint8_t> comp;
        if (CompressZlib(chunk.rawBytes, comp) && comp.size() + 16u < chunk.rawBytes.size()) {
            payload = std::move(comp);
            useCompressed = true;
        }
    }
    if (!useCompressed) {
        payload = chunk.rawBytes;
    }

    const std::uint32_t rawCrc = CudocV2Storage::ComputeCrc32(chunk.rawBytes.data(), chunk.rawBytes.size());
    ChunkFrameHeader hdr{};
    hdr.magic[0] = 'C'; hdr.magic[1] = 'H'; hdr.magic[2] = 'N'; hdr.magic[3] = 'K';
    hdr.chunkType = static_cast<std::uint32_t>(chunk.type);
    hdr.uncompressedLen = static_cast<std::uint32_t>(chunk.rawBytes.size());
    hdr.storedLen = static_cast<std::uint32_t>(payload.size());
    hdr.crc32 = rawCrc;
    hdr.compressed = useCompressed ? 1u : 0u;
    std::memset(hdr.sha256Hex, '0', 64);
    if (chunk.sha256.size() == 64u) {
        std::memcpy(hdr.sha256Hex, chunk.sha256.data(), 64);
    }
    hdr.keyLen = static_cast<std::uint32_t>(chunk.key.size());

    const std::size_t frameSize = sizeof(ChunkFrameHeader) + chunk.key.size() + payload.size();
    const std::size_t oldSz = outBuf.size();
    outBuf.resize(oldSz + frameSize);
    std::uint8_t* p = outBuf.data() + oldSz;
    std::memcpy(p, &hdr, sizeof(ChunkFrameHeader));
    p += sizeof(ChunkFrameHeader);
    if (!chunk.key.empty()) {
        std::memcpy(p, chunk.key.data(), chunk.key.size());
        p += chunk.key.size();
    }
    if (!payload.empty()) {
        std::memcpy(p, payload.data(), payload.size());
    }

    outEntry.type = hdr.chunkType;
    outEntry.offset = currentOffset;
    outEntry.frameBytes = frameSize;
    outEntry.uncompressedLen = hdr.uncompressedLen;
    outEntry.storedLen = hdr.storedLen;
    outEntry.crc32 = hdr.crc32;
    outEntry.compressed = useCompressed;
    outEntry.sha256 = chunk.sha256;
}

bool ReadChunkFromBuffer(
    const std::uint8_t* fileBytes,
    std::size_t fileSize,
    const std::string& expectedKey,
    const DirectoryEntry& entry,
    std::vector<std::uint8_t>& outRaw,
    std::string* outErr)
{
    if (entry.offset + entry.frameBytes > fileSize || entry.frameBytes < sizeof(ChunkFrameHeader)) {
        if (outErr) *outErr = "Chunk '" + expectedKey + "' fuera de limites del archivo.";
        return false;
    }
    ChunkFrameHeader hdr{};
    std::memcpy(&hdr, fileBytes + entry.offset, sizeof(ChunkFrameHeader));
    if (std::memcmp(hdr.magic, "CHNK", 4) != 0) {
        if (outErr) *outErr = "Cabecera CHNK corrupta en '" + expectedKey + "'.";
        return false;
    }
    const std::size_t needed = sizeof(ChunkFrameHeader) + static_cast<std::size_t>(hdr.keyLen) + static_cast<std::size_t>(hdr.storedLen);
    if (needed != entry.frameBytes || entry.offset + needed > fileSize) {
        if (outErr) *outErr = "Longitud de frame inconsistente en '" + expectedKey + "'.";
        return false;
    }
    const std::uint8_t* payloadPtr = fileBytes + entry.offset + sizeof(ChunkFrameHeader) + hdr.keyLen;
    if (hdr.compressed != 0u) {
        if (!DecompressZlib(payloadPtr, hdr.storedLen, hdr.uncompressedLen, outRaw)) {
            if (outErr) *outErr = "Fallo al descomprimir zlib en '" + expectedKey + "'.";
            return false;
        }
    } else {
        outRaw.assign(payloadPtr, payloadPtr + hdr.storedLen);
    }

    const std::uint32_t actualCrc = CudocV2Storage::ComputeCrc32(outRaw.data(), outRaw.size());
    if (actualCrc != hdr.crc32 || actualCrc != entry.crc32) {
        if (outErr) *outErr = "CRC32 invalido en chunk '" + expectedKey + "'.";
        return false;
    }
    const std::string actualSha = CudocV2Storage::ComputeSha256Hex(outRaw.data(), outRaw.size());
    const std::string hdrSha(hdr.sha256Hex, 64);
    if (actualSha != hdrSha || (!entry.sha256.empty() && actualSha != entry.sha256)) {
        if (outErr) *outErr = "SHA-256 invalido en chunk '" + expectedKey + "'.";
        return false;
    }
    return true;
}

// ============================================================================
// DocumentModel <-> JSON Chunks + Content-Addressed Blob Store
// ============================================================================

json RectToJson(const DocRect& r) {
    return json{ { "x", r.x }, { "y", r.y }, { "w", r.w }, { "h", r.h } };
}

DocRect JsonToRect(const json& j) {
    DocRect r{};
    if (j.is_object()) {
        r.x = j.value("x", 0.0);
        r.y = j.value("y", 0.0);
        r.w = j.value("w", 0.0);
        r.h = j.value("h", 0.0);
    }
    return r;
}

struct BlobCollector {
    std::map<std::string, std::vector<std::uint8_t>> shaToBytes;
    std::size_t deduplicatedCount = 0;

    std::string Put(const std::vector<std::uint8_t>& bytes) {
        if (bytes.empty()) return {};
        const std::string sha = CudocV2Storage::ComputeSha256Hex(bytes.data(), bytes.size());
        auto it = shaToBytes.find(sha);
        if (it != shaToBytes.end()) {
            ++deduplicatedCount;
            return sha;
        }
        shaToBytes.emplace(sha, bytes);
        return sha;
    }
};

json SerializeObjectV2(const AnnotationObject& obj, BlobCollector& blobs) {
    json j;
    j["id"] = obj.id;
    j["zOrder"] = obj.zOrder;
    j["kind"] = static_cast<int>(obj.kind);
    j["bounds"] = RectToJson(obj.bounds);
    j["strokeColor"] = obj.strokeColor.PackRgba();
    j["fillColor"] = obj.fillColor.PackRgba();
    j["strokeWidth"] = obj.strokeWidth;
    j["isHighlighter"] = obj.isHighlighter;
    if (!obj.stableUuid.empty()) j["stableUuid"] = obj.stableUuid;
    if (!obj.assetSha256.empty()) j["assetSha256"] = obj.assetSha256;
    if (obj.layerId != 1) j["layerId"] = obj.layerId;
    if (obj.anchorObjectId != 0) {
        j["anchorObjectId"] = obj.anchorObjectId;
        j["anchorOffset"] = { obj.anchorOffset.x, obj.anchorOffset.y };
        if (obj.anchorInLocalCoords) j["anchorInLocalCoords"] = true;
    }
    if (std::abs(obj.rotationDeg) > 1e-9) j["rotationDeg"] = obj.rotationDeg;
    if (obj.opacity < 0.9999) j["opacity"] = obj.opacity;
    if (obj.groupId != 0) j["groupId"] = obj.groupId;
    if (obj.lockedInPlace) j["lockedInPlace"] = true;
    if (obj.isRedaction) j["isRedaction"] = true;
    if (!obj.tags.empty()) j["tags"] = obj.tags;
    if (!obj.imageCrop.IsFull()) {
        j["imageCrop"] = { obj.imageCrop.left, obj.imageCrop.top, obj.imageCrop.right, obj.imageCrop.bottom };
    }
    if (!obj.htrRecognizedTextUtf8.empty()) j["htrText"] = obj.htrRecognizedTextUtf8;
    if (!obj.audioAssetKey.empty()) j["audioAssetKey"] = obj.audioAssetKey;
    if (obj.inkStartTimeMs != 0) j["inkStartTimeMs"] = obj.inkStartTimeMs;
    if (obj.inkEndTimeMs != 0) j["inkEndTimeMs"] = obj.inkEndTimeMs;

    // Ink
    if (obj.kind == ObjectKind::InkStroke || !obj.inkPoints.empty()) {
        j["penStyle"] = static_cast<int>(obj.penStyle);
        j["stabilization"] = obj.stabilization;
        if (obj.inkSnapped) j["inkSnapped"] = true;
        json pts = json::array();
        for (const auto& pt : obj.inkPoints) {
            pts.push_back({ pt.x, pt.y, pt.pressure, pt.tiltXDeg, pt.tiltYDeg, pt.timestampMs });
        }
        j["inkPoints"] = std::move(pts);
    }

    // Shape / Connector
    if (obj.kind == ObjectKind::Shape) {
        j["shapeKind"] = static_cast<int>(obj.shapeKind);
        j["shapeStart"] = { obj.shapeStart.x, obj.shapeStart.y };
        j["shapeEnd"] = { obj.shapeEnd.x, obj.shapeEnd.y };
        if (obj.connectorFromId != 0) j["connectorFromId"] = obj.connectorFromId;
        if (obj.connectorToId != 0) j["connectorToId"] = obj.connectorToId;
    }

    // Text / Rich text
    if (!obj.textUtf8.empty()) j["text"] = obj.textUtf8;
    if (obj.fontFamilyUtf8 != "Segoe UI") j["fontFamily"] = obj.fontFamilyUtf8;
    if (std::abs(obj.fontSizePt - 14.0) > 1e-6) j["fontSizePt"] = obj.fontSizePt;
    if (obj.bold) j["bold"] = true;
    if (obj.italic) j["italic"] = true;
    if (obj.underline) j["underline"] = true;
    if (!obj.listStyleUtf8.empty()) j["listStyle"] = obj.listStyleUtf8;

    // Image / PdfCard / Printout
    if (!obj.assetKey.empty()) j["assetKey"] = obj.assetKey;
    if (!obj.pngBytes.empty()) {
        j["inlinePngBlobSha"] = blobs.Put(obj.pngBytes);
    }
    if (obj.imagePixelW != 0) j["imagePixelW"] = obj.imagePixelW;
    if (obj.imagePixelH != 0) j["imagePixelH"] = obj.imagePixelH;
    if (!obj.captionUtf8.empty()) j["caption"] = obj.captionUtf8;
    if (!obj.pdfSourcePathUtf8.empty()) j["pdfSourcePath"] = obj.pdfSourcePathUtf8;
    if (!obj.pdfSourceAssetKey.empty()) j["pdfSourceAssetKey"] = obj.pdfSourceAssetKey;
    if (obj.pdfSourcePageIndex0 != 0) j["pdfSourcePageIndex0"] = obj.pdfSourcePageIndex0;
    if (!obj.printoutTextUtf8.empty()) j["printoutText"] = obj.printoutTextUtf8;
    if (obj.printoutTextFromOcr) j["printoutTextFromOcr"] = true;
    if (!obj.printoutSourceKindUtf8.empty()) j["printoutSourceKind"] = obj.printoutSourceKindUtf8;
    if (!obj.printoutSourceNameUtf8.empty()) j["printoutSourceName"] = obj.printoutSourceNameUtf8;
    if (!obj.printoutTextRuns.empty()) {
        json arr = json::array();
        for (const auto& r : obj.printoutTextRuns) {
            arr.push_back({ { "text", r.textUtf8 }, { "rect", RectToJson(r.rectNorm) } });
        }
        j["printoutTextRuns"] = std::move(arr);
    }
    if (!obj.pdfQuadPointsNorm.empty()) {
        json arr = json::array();
        for (const auto& q : obj.pdfQuadPointsNorm) arr.push_back(RectToJson(q));
        j["pdfQuads"] = std::move(arr);
    }

    // Study / STEM / Table / Code
    if (obj.tapeRevealed) j["tapeRevealed"] = true;
    if (!obj.formulaExprUtf8.empty()) j["formulaExpr"] = obj.formulaExprUtf8;
    if (!obj.formulaVarNameUtf8.empty()) j["formulaVarName"] = obj.formulaVarNameUtf8;
    if (!obj.evaluatedResultUtf8.empty()) j["evaluatedResult"] = obj.evaluatedResultUtf8;
    if (!obj.stepCheckInputUtf8.empty()) j["stepCheckInput"] = obj.stepCheckInputUtf8;
    if (!obj.stepCheckStatusUtf8.empty()) j["stepCheckStatus"] = obj.stepCheckStatusUtf8;
    if (obj.mathSubMode != MathSubMode::VarSub) j["mathSubMode"] = static_cast<int>(obj.mathSubMode);
    if (obj.hasSlider) {
        j["hasSlider"] = true;
        j["sliderMin"] = obj.sliderMin;
        j["sliderMax"] = obj.sliderMax;
        j["sliderValue"] = obj.sliderValue;
    }
    if (!obj.circuitNetlistUtf8.empty()) j["circuitNetlist"] = obj.circuitNetlistUtf8;
    if (!obj.plotConfigUtf8.empty()) j["plotConfig"] = obj.plotConfigUtf8;
    if (!obj.calcModelIdUtf8.empty()) j["calcModelId"] = obj.calcModelIdUtf8;
    if (!obj.calcKeySeqUtf8.empty()) j["calcKeySeq"] = obj.calcKeySeqUtf8;
    if (!obj.calcLatexUtf8.empty()) j["calcLatex"] = obj.calcLatexUtf8;
    if (!obj.tableJsonUtf8.empty()) j["tableJson"] = obj.tableJsonUtf8;
    if (!obj.codeLanguageUtf8.empty()) j["codeLanguage"] = obj.codeLanguageUtf8;

    // Link / Video / Html / GIF
    if (!obj.linkUrlUtf8.empty()) j["linkUrl"] = obj.linkUrlUtf8;
    if (!obj.linkTitleUtf8.empty()) j["linkTitle"] = obj.linkTitleUtf8;
    if (!obj.linkDescriptionUtf8.empty()) j["linkDescription"] = obj.linkDescriptionUtf8;
    if (obj.linkTargetPageIndex >= 0) j["linkTargetPageIndex"] = obj.linkTargetPageIndex;

    if (!obj.videoSourcePathUtf8.empty()) j["videoSourcePath"] = obj.videoSourcePathUtf8;
    if (!obj.videoAssetKey.empty()) j["videoAssetKey"] = obj.videoAssetKey;
    if (obj.videoDurationMs != 0) j["videoDurationMs"] = obj.videoDurationMs;
    if (obj.videoPositionMs != 0) j["videoPositionMs"] = obj.videoPositionMs;
    if (!obj.videoPosterPngBytes.empty()) j["videoPosterBlobSha"] = blobs.Put(obj.videoPosterPngBytes);
    if (obj.videoMuted) j["videoMuted"] = true;
    if (std::abs(obj.videoPlaybackRate - 1.0) > 1e-6) j["videoPlaybackRate"] = obj.videoPlaybackRate;
    if (obj.videoLoop) j["videoLoop"] = true;

    if (!obj.htmlSourceUtf8.empty()) j["htmlSource"] = obj.htmlSourceUtf8;
    if (!obj.htmlUrlUtf8.empty()) j["htmlUrl"] = obj.htmlUrlUtf8;
    if (!obj.htmlTitleUtf8.empty()) j["htmlTitle"] = obj.htmlTitleUtf8;
    if (obj.htmlInteractive) j["htmlInteractive"] = true;
    if (obj.htmlAllowNetwork) j["htmlAllowNetwork"] = true;
    if (!obj.htmlSnapshotPngBytes.empty()) j["htmlSnapshotBlobSha"] = blobs.Put(obj.htmlSnapshotPngBytes);

    if (obj.gifPaused) j["gifPaused"] = true;
    if (obj.gifFrameCount != 0) j["gifFrameCount"] = obj.gifFrameCount;
    if (obj.gifAvgDelayMs != 100) j["gifAvgDelayMs"] = obj.gifAvgDelayMs;

    return j;
}

AnnotationObject DeserializeObjectV2(
    const json& j,
    const std::unordered_map<std::string, std::vector<std::uint8_t>>& shaBlobs)
{
    AnnotationObject obj{};
    obj.id = j.value("id", std::uint64_t{ 0 });
    obj.zOrder = j.value("zOrder", std::uint64_t{ 0 });
    obj.kind = static_cast<ObjectKind>(std::clamp(j.value("kind", 0), 0, 15));
    obj.bounds = JsonToRect(j.value("bounds", json::object()));
    obj.strokeColor = DocColor::UnpackRgba(j.value("strokeColor", obj.strokeColor.PackRgba()));
    obj.fillColor = DocColor::UnpackRgba(j.value("fillColor", obj.fillColor.PackRgba()));
    obj.strokeWidth = j.value("strokeWidth", 2.5);
    obj.isHighlighter = j.value("isHighlighter", false);
    obj.stableUuid = j.value("stableUuid", "");
    obj.assetSha256 = j.value("assetSha256", "");
    obj.layerId = j.value("layerId", std::uint64_t{ 1 });
    obj.anchorObjectId = j.value("anchorObjectId", std::uint64_t{ 0 });
    if (j.contains("anchorOffset") && j["anchorOffset"].is_array() && j["anchorOffset"].size() >= 2) {
        obj.anchorOffset = { j["anchorOffset"][0].get<double>(), j["anchorOffset"][1].get<double>() };
    }
    obj.anchorInLocalCoords = j.value("anchorInLocalCoords", false);
    obj.rotationDeg = j.value("rotationDeg", 0.0);
    obj.opacity = j.value("opacity", 1.0);
    obj.groupId = j.value("groupId", std::uint64_t{ 0 });
    obj.lockedInPlace = j.value("lockedInPlace", false);
    obj.isRedaction = j.value("isRedaction", false);
    if (j.contains("tags") && j["tags"].is_array()) {
        for (const auto& t : j["tags"]) if (t.is_string()) obj.tags.push_back(t.get<std::string>());
    }
    if (j.contains("imageCrop") && j["imageCrop"].is_array() && j["imageCrop"].size() >= 4) {
        obj.imageCrop.left = j["imageCrop"][0].get<double>();
        obj.imageCrop.top = j["imageCrop"][1].get<double>();
        obj.imageCrop.right = j["imageCrop"][2].get<double>();
        obj.imageCrop.bottom = j["imageCrop"][3].get<double>();
        obj.imageCrop.Clamp();
    }
    obj.htrRecognizedTextUtf8 = j.value("htrText", "");
    obj.audioAssetKey = j.value("audioAssetKey", "");
    obj.inkStartTimeMs = j.value("inkStartTimeMs", std::uint64_t{ 0 });
    obj.inkEndTimeMs = j.value("inkEndTimeMs", std::uint64_t{ 0 });

    obj.penStyle = static_cast<InkPenStyle>(std::clamp(j.value("penStyle", 0), 0, 5));
    obj.stabilization = j.value("stabilization", 0.20);
    obj.inkSnapped = j.value("inkSnapped", false);
    if (j.contains("inkPoints") && j["inkPoints"].is_array()) {
        obj.inkPoints.reserve(j["inkPoints"].size());
        for (const auto& p : j["inkPoints"]) {
            if (!p.is_array() || p.size() < 2) continue;
            InkPoint ip{};
            ip.x = p[0].get<double>();
            ip.y = p[1].get<double>();
            ip.pressure = (p.size() >= 3) ? p[2].get<float>() : 0.5f;
            ip.tiltXDeg = (p.size() >= 4) ? p[3].get<float>() : 0.0f;
            ip.tiltYDeg = (p.size() >= 5) ? p[4].get<float>() : 0.0f;
            ip.timestampMs = (p.size() >= 6) ? p[5].get<std::uint64_t>() : 0ull;
            obj.inkPoints.push_back(ip);
        }
    }

    obj.shapeKind = static_cast<ShapeKind>(std::clamp(j.value("shapeKind", 2), 0, 5));
    if (j.contains("shapeStart") && j["shapeStart"].is_array() && j["shapeStart"].size() >= 2) {
        obj.shapeStart = { j["shapeStart"][0].get<double>(), j["shapeStart"][1].get<double>() };
    }
    if (j.contains("shapeEnd") && j["shapeEnd"].is_array() && j["shapeEnd"].size() >= 2) {
        obj.shapeEnd = { j["shapeEnd"][0].get<double>(), j["shapeEnd"][1].get<double>() };
    }
    obj.connectorFromId = j.value("connectorFromId", std::uint64_t{ 0 });
    obj.connectorToId = j.value("connectorToId", std::uint64_t{ 0 });

    obj.textUtf8 = j.value("text", "");
    obj.fontFamilyUtf8 = j.value("fontFamily", "Segoe UI");
    obj.fontSizePt = j.value("fontSizePt", 14.0);
    obj.bold = j.value("bold", false);
    obj.italic = j.value("italic", false);
    obj.underline = j.value("underline", false);
    obj.listStyleUtf8 = j.value("listStyle", "");

    obj.assetKey = j.value("assetKey", "");
    if (const std::string sha = j.value("inlinePngBlobSha", ""); !sha.empty()) {
        auto it = shaBlobs.find(sha);
        if (it != shaBlobs.end()) obj.pngBytes = it->second;
    }
    obj.imagePixelW = j.value("imagePixelW", 0);
    obj.imagePixelH = j.value("imagePixelH", 0);
    obj.captionUtf8 = j.value("caption", "");
    obj.pdfSourcePathUtf8 = j.value("pdfSourcePath", "");
    obj.pdfSourceAssetKey = j.value("pdfSourceAssetKey", "");
    obj.pdfSourcePageIndex0 = j.value("pdfSourcePageIndex0", 0);
    obj.printoutTextUtf8 = j.value("printoutText", "");
    obj.printoutTextFromOcr = j.value("printoutTextFromOcr", false);
    obj.printoutSourceKindUtf8 = j.value("printoutSourceKind", "");
    obj.printoutSourceNameUtf8 = j.value("printoutSourceName", "");
    if (j.contains("printoutTextRuns") && j["printoutTextRuns"].is_array()) {
        for (const auto& r : j["printoutTextRuns"]) {
            if (!r.is_object()) continue;
            PdfTextRunBox tb{};
            tb.textUtf8 = r.value("text", "");
            tb.rectNorm = JsonToRect(r.value("rect", json::object()));
            obj.printoutTextRuns.push_back(std::move(tb));
        }
    }
    if (j.contains("pdfQuads") && j["pdfQuads"].is_array()) {
        for (const auto& q : j["pdfQuads"]) obj.pdfQuadPointsNorm.push_back(JsonToRect(q));
    }

    obj.tapeRevealed = j.value("tapeRevealed", false);
    obj.formulaExprUtf8 = j.value("formulaExpr", "");
    obj.formulaVarNameUtf8 = j.value("formulaVarName", "");
    obj.evaluatedResultUtf8 = j.value("evaluatedResult", "");
    obj.stepCheckInputUtf8 = j.value("stepCheckInput", "");
    obj.stepCheckStatusUtf8 = j.value("stepCheckStatus", "");
    obj.mathSubMode = static_cast<MathSubMode>(std::clamp(j.value("mathSubMode", 0), 0, 2));
    obj.hasSlider = j.value("hasSlider", false);
    obj.sliderMin = j.value("sliderMin", 0.0);
    obj.sliderMax = j.value("sliderMax", 100.0);
    obj.sliderValue = j.value("sliderValue", 0.0);
    obj.circuitNetlistUtf8 = j.value("circuitNetlist", "");
    obj.plotConfigUtf8 = j.value("plotConfig", "");
    obj.calcModelIdUtf8 = j.value("calcModelId", "");
    obj.calcKeySeqUtf8 = j.value("calcKeySeq", "");
    obj.calcLatexUtf8 = j.value("calcLatex", "");
    obj.tableJsonUtf8 = j.value("tableJson", "");
    obj.codeLanguageUtf8 = j.value("codeLanguage", "");

    obj.linkUrlUtf8 = j.value("linkUrl", "");
    obj.linkTitleUtf8 = j.value("linkTitle", "");
    obj.linkDescriptionUtf8 = j.value("linkDescription", "");
    obj.linkTargetPageIndex = j.value("linkTargetPageIndex", -1);

    obj.videoSourcePathUtf8 = j.value("videoSourcePath", "");
    obj.videoAssetKey = j.value("videoAssetKey", "");
    obj.videoDurationMs = j.value("videoDurationMs", std::uint64_t{ 0 });
    obj.videoPositionMs = j.value("videoPositionMs", std::uint64_t{ 0 });
    if (const std::string sha = j.value("videoPosterBlobSha", ""); !sha.empty()) {
        auto it = shaBlobs.find(sha);
        if (it != shaBlobs.end()) obj.videoPosterPngBytes = it->second;
    }
    obj.videoMuted = j.value("videoMuted", false);
    obj.videoPlaybackRate = j.value("videoPlaybackRate", 1.0);
    obj.videoLoop = j.value("videoLoop", false);

    obj.htmlSourceUtf8 = j.value("htmlSource", "");
    obj.htmlUrlUtf8 = j.value("htmlUrl", "");
    obj.htmlTitleUtf8 = j.value("htmlTitle", "");
    obj.htmlInteractive = j.value("htmlInteractive", false);
    obj.htmlAllowNetwork = j.value("htmlAllowNetwork", false);
    if (const std::string sha = j.value("htmlSnapshotBlobSha", ""); !sha.empty()) {
        auto it = shaBlobs.find(sha);
        if (it != shaBlobs.end()) obj.htmlSnapshotPngBytes = it->second;
    }

    obj.gifPaused = j.value("gifPaused", false);
    obj.gifFrameCount = j.value("gifFrameCount", 0);
    obj.gifAvgDelayMs = j.value("gifAvgDelayMs", 100);
    return obj;
}

json SerializePageV2(const PageModel& pg, BlobCollector& blobs) {
    json pj;
    pj["pageId"] = pg.pageId;
    pj["widthPt"] = pg.widthPt;
    pj["heightPt"] = pg.heightPt;
    pj["rotationDeg"] = pg.rotationDeg;
    pj["crop"] = { pg.crop.left, pg.crop.top, pg.crop.right, pg.crop.bottom };
    pj["background"] = static_cast<int>(pg.background);
    pj["widthExtent"] = static_cast<int>(pg.widthExtent);
    pj["heightExtent"] = static_cast<int>(pg.heightExtent);
    pj["paperPresetId"] = pg.paperPresetIdUtf8;
    pj["extentUnit"] = pg.extentUnitUtf8;
    if (!pg.pageTitleUtf8.empty()) pj["pageTitle"] = pg.pageTitleUtf8;
    if (!pg.sectionNameUtf8.empty()) pj["sectionName"] = pg.sectionNameUtf8;
    pj["hasPdfSource"] = pg.hasPdfSource;
    if (!pg.sourcePdfPathUtf8.empty()) pj["sourcePdfPath"] = pg.sourcePdfPathUtf8;
    if (!pg.sourcePdfAssetKey.empty()) pj["sourcePdfAssetKey"] = pg.sourcePdfAssetKey;
    pj["sourcePageIndex0"] = pg.sourcePageIndex0;
    if (!pg.extractedTextUtf8.empty()) pj["extractedText"] = pg.extractedTextUtf8;
    if (!pg.ocrTextUtf8.empty()) pj["ocrText"] = pg.ocrTextUtf8;
    pj["activeLayerId"] = pg.activeLayerId;

    if (!pg.pdfLinks.empty()) {
        json arr = json::array();
        for (const auto& l : pg.pdfLinks) {
            arr.push_back({ { "rect", RectToJson(l.rectNorm) }, { "targetPage0", l.targetPage0 }, { "uri", l.uriUtf8 }, { "title", l.titleUtf8 } });
        }
        pj["pdfLinks"] = std::move(arr);
    }
    if (!pg.formFields.empty()) {
        json arr = json::array();
        for (const auto& ff : pg.formFields) {
            arr.push_back({ { "name", ff.nameUtf8 }, { "fieldType", ff.fieldTypeUtf8 }, { "value", ff.valueUtf8 },
                            { "rect", RectToJson(ff.rectNorm) }, { "checked", ff.checked }, { "readOnly", ff.readOnly } });
        }
        pj["formFields"] = std::move(arr);
    }
    if (!pg.textBoxes.empty()) {
        json arr = json::array();
        for (const auto& tb : pg.textBoxes) {
            arr.push_back({ { "text", tb.textUtf8 }, { "rect", RectToJson(tb.rectNorm) } });
        }
        pj["textBoxes"] = std::move(arr);
    }

    json objs = json::array();
    for (const auto& o : pg.objects) {
        objs.push_back(SerializeObjectV2(o, blobs));
    }
    pj["objects"] = std::move(objs);
    return pj;
}

PageModel DeserializePageV2(
    const json& pj,
    const std::unordered_map<std::string, std::vector<std::uint8_t>>& shaBlobs)
{
    PageModel pg{};
    pg.pageId = pj.value("pageId", std::uint64_t{ 0 });
    pg.widthPt = pj.value("widthPt", 595.0);
    pg.heightPt = pj.value("heightPt", 842.0);
    pg.rotationDeg = pj.value("rotationDeg", 0);
    if (pj.contains("crop") && pj["crop"].is_array() && pj["crop"].size() >= 4) {
        pg.crop.left = pj["crop"][0].get<double>();
        pg.crop.top = pj["crop"][1].get<double>();
        pg.crop.right = pj["crop"][2].get<double>();
        pg.crop.bottom = pj["crop"][3].get<double>();
        pg.crop.Clamp();
    }
    pg.background = static_cast<PaperPattern>(std::clamp(pj.value("background", 0), 0, 10));
    pg.widthExtent = static_cast<PageExtentMode>(std::clamp(pj.value("widthExtent", 0), 0, 1));
    pg.heightExtent = static_cast<PageExtentMode>(std::clamp(pj.value("heightExtent", 0), 0, 1));
    pg.paperPresetIdUtf8 = pj.value("paperPresetId", "A4");
    pg.extentUnitUtf8 = pj.value("extentUnit", "pt");
    pg.pageTitleUtf8 = pj.value("pageTitle", "");
    pg.sectionNameUtf8 = pj.value("sectionName", "");
    pg.hasPdfSource = pj.value("hasPdfSource", false);
    pg.sourcePdfPathUtf8 = pj.value("sourcePdfPath", "");
    pg.sourcePdfAssetKey = pj.value("sourcePdfAssetKey", "");
    pg.sourcePageIndex0 = pj.value("sourcePageIndex0", 0);
    pg.extractedTextUtf8 = pj.value("extractedText", "");
    pg.ocrTextUtf8 = pj.value("ocrText", "");
    pg.activeLayerId = pj.value("activeLayerId", std::uint64_t{ 1 });

    if (pj.contains("pdfLinks") && pj["pdfLinks"].is_array()) {
        for (const auto& l : pj["pdfLinks"]) {
            PdfLinkRect r{};
            r.rectNorm = JsonToRect(l.value("rect", json::object()));
            r.targetPage0 = l.value("targetPage0", -1);
            r.uriUtf8 = l.value("uri", "");
            r.titleUtf8 = l.value("title", "");
            pg.pdfLinks.push_back(std::move(r));
        }
    }
    if (pj.contains("formFields") && pj["formFields"].is_array()) {
        for (const auto& ff : pj["formFields"]) {
            PdfFormField f{};
            f.nameUtf8 = ff.value("name", "");
            f.fieldTypeUtf8 = ff.value("fieldType", "");
            f.valueUtf8 = ff.value("value", "");
            f.rectNorm = JsonToRect(ff.value("rect", json::object()));
            f.checked = ff.value("checked", false);
            f.readOnly = ff.value("readOnly", false);
            pg.formFields.push_back(std::move(f));
        }
    }
    if (pj.contains("textBoxes") && pj["textBoxes"].is_array()) {
        for (const auto& tb : pj["textBoxes"]) {
            PdfTextRunBox b{};
            b.textUtf8 = tb.value("text", "");
            b.rectNorm = JsonToRect(tb.value("rect", json::object()));
            pg.textBoxes.push_back(std::move(b));
        }
    }
    if (pj.contains("objects") && pj["objects"].is_array()) {
        pg.objects.reserve(pj["objects"].size());
        for (const auto& oj : pj["objects"]) {
            pg.objects.push_back(DeserializeObjectV2(oj, shaBlobs));
        }
    }
    return pg;
}

std::vector<LogicalChunk> BuildLogicalChunks(const DocumentModel& doc, std::size_t& outBlobsDeduplicated) {
    BlobCollector blobs;
    std::vector<LogicalChunk> chunks;

    // 1. Named assets -> SHA-256 content-addressed map (deterministic order)
    json assetKeyToSha = json::object();
    std::map<std::string, const std::vector<std::uint8_t>*> sortedAssets;
    for (const auto& [k, v] : doc.Assets()) sortedAssets.emplace(k, &v);
    for (const auto& [k, bytesPtr] : sortedAssets) {
        const std::string sha = blobs.Put(*bytesPtr);
        if (!sha.empty()) assetKeyToSha[k] = sha;
    }

    // 2. Individual page chunks (keyed by stable pageId so editing 1 page dirties ONLY 1 chunk!)
    json pageOrder = json::array();
    for (std::size_t i = 0; i < doc.Pages().size(); ++i) {
        const auto& pg = doc.Pages()[i];
        const std::uint64_t pid = (pg.pageId != 0) ? pg.pageId : static_cast<std::uint64_t>(i + 1u);
        const std::string key = "page/" + std::to_string(pid);
        pageOrder.push_back(key);
        const std::string dumped = SerializePageV2(pg, blobs).dump();
        LogicalChunk ch{};
        ch.key = key;
        ch.type = CudocV2ChunkType::Page;
        ch.rawBytes.assign(dumped.begin(), dumped.end());
        ch.allowCompress = true;
        ch.sha256 = CudocV2Storage::ComputeSha256Hex(ch.rawBytes.data(), ch.rawBytes.size());
        chunks.push_back(std::move(ch));
    }

    // 3. Infinite Canvas objects chunk
    {
        json arr = json::array();
        for (const auto& o : doc.CanvasObjects()) arr.push_back(SerializeObjectV2(o, blobs));
        const std::string dumped = json{ { "canvasBackground", static_cast<int>(doc.CanvasBackground()) }, { "objects", std::move(arr) } }.dump();
        LogicalChunk ch{};
        ch.key = "canvas";
        ch.type = CudocV2ChunkType::Canvas;
        ch.rawBytes.assign(dumped.begin(), dumped.end());
        ch.allowCompress = true;
        ch.sha256 = CudocV2Storage::ComputeSha256Hex(ch.rawBytes.data(), ch.rawBytes.size());
        chunks.push_back(std::move(ch));
    }

    // 4. Extensions (sorted deterministically)
    std::map<std::string, std::string> sortedExt(doc.ExtensionPayloads().begin(), doc.ExtensionPayloads().end());
    json extKeys = json::array();
    for (const auto& [k, val] : sortedExt) {
        const std::string ck = "ext/" + k;
        extKeys.push_back(k);
        LogicalChunk ch{};
        ch.key = ck;
        ch.type = CudocV2ChunkType::Extension;
        ch.rawBytes.assign(val.begin(), val.end());
        ch.allowCompress = true;
        ch.sha256 = CudocV2Storage::ComputeSha256Hex(ch.rawBytes.data(), ch.rawBytes.size());
        chunks.push_back(std::move(ch));
    }

    // 5. CRDT operation log chunk
    if (!doc.CrdtOps().empty()) {
        json arr = json::array();
        for (const auto& op : doc.CrdtOps()) {
            arr.push_back({
                { "seq", op.seq },
                { "lamport", op.lamportClock },
                { "actor", op.actorIdUtf8 },
                { "objectUuid", op.objectUuid },
                { "opKind", op.opKindUtf8 },
                { "payload", op.payloadJsonUtf8 }
            });
        }
        const std::string dumped = json{ { "ops", std::move(arr) } }.dump();
        LogicalChunk ch{};
        ch.key = "crdt/oplog";
        ch.type = CudocV2ChunkType::CrdtOpLog;
        ch.rawBytes.assign(dumped.begin(), dumped.end());
        ch.allowCompress = true;
        ch.sha256 = CudocV2Storage::ComputeSha256Hex(ch.rawBytes.data(), ch.rawBytes.size());
        chunks.push_back(std::move(ch));
    }

    // 6. Content-addressed binary blobs (each unique SHA-256 stored ONCE!)
    for (auto& [sha, bytes] : blobs.shaToBytes) {
        LogicalChunk ch{};
        ch.key = "blob/" + sha;
        ch.type = CudocV2ChunkType::Blob;
        ch.rawBytes = std::move(bytes);
        ch.allowCompress = !LooksAlreadyCompressed(ch.rawBytes);
        ch.sha256 = sha;
        chunks.push_back(std::move(ch));
    }
    outBlobsDeduplicated = blobs.deduplicatedCount;

    // 7. Manifest chunk
    json layersArr = json::array();
    for (const auto& l : doc.Layers()) {
        layersArr.push_back({ { "id", l.id }, { "name", l.nameUtf8 }, { "visible", l.visible },
                              { "locked", l.locked }, { "includeInExport", l.includeInExport }, { "opacity", l.opacity } });
    }
    json linksArr = json::array();
    for (const auto& il : doc.InkLinks()) {
        linksArr.push_back({
            { "id", il.id }, { "sourceDocPath", il.sourceDocPathUtf8 }, { "sourcePage0", il.sourcePageIndex0 },
            { "sourceRect", { il.sourceRectNorm.left, il.sourceRectNorm.top, il.sourceRectNorm.right, il.sourceRectNorm.bottom } },
            { "targetIsCanvas", il.targetIsCanvas }, { "targetPage0", il.targetPageIndex0 },
            { "targetObjectId", il.targetObjectId }, { "label", il.labelUtf8 }
        });
    }
    json colArr = json::array();
    for (const auto& c : doc.CollapsedRanges()) {
        colArr.push_back({ { "start", c.startPage0 }, { "end", c.endPage0 }, { "collapsed", c.collapsed } });
    }
    json bmArr = json::array();
    for (const auto& b : doc.Bookmarks()) {
        bmArr.push_back({ { "id", b.id }, { "title", b.titleUtf8 }, { "pageIndex", b.pageIndex }, { "worldY", b.worldY }, { "level", b.level } });
    }
    json attArr = json::array();
    for (const auto& a : doc.Attachments()) {
        attArr.push_back({ { "filename", a.filenameUtf8 }, { "mimeType", a.mimeTypeUtf8 }, { "assetKey", a.assetKey }, { "sizeBytes", a.sizeBytes } });
    }

    const json manifest = {
        { "format", "CuadernU.cudoc.v2" },
        { "version", 2 },
        { "documentUuid", doc.DocumentUuid() },
        { "title", doc.Title() },
        { "mode", static_cast<int>(doc.Mode()) },
        { "doublePageSpread", doc.DoublePageSpread() },
        { "activeLayerId", doc.ActiveLayerId() },
        { "counters", {
            { "nextObjectId", doc.NextObjectId() },
            { "nextPageId", doc.NextPageId() },
            { "nextZOrder", doc.NextZOrder() },
            { "nextAssetSeq", doc.NextAssetSeq() }
        } },
        { "pageOrder", std::move(pageOrder) },
        { "assetKeyToSha", std::move(assetKeyToSha) },
        { "extensionKeys", std::move(extKeys) },
        { "layers", std::move(layersArr) },
        { "inkLinks", std::move(linksArr) },
        { "collapsedRanges", std::move(colArr) },
        { "bookmarks", std::move(bmArr) },
        { "attachments", std::move(attArr) },
        { "hasCrdtOps", !doc.CrdtOps().empty() }
    };
    const std::string manDump = manifest.dump();
    LogicalChunk manChunk{};
    manChunk.key = "manifest";
    manChunk.type = CudocV2ChunkType::Manifest;
    manChunk.rawBytes.assign(manDump.begin(), manDump.end());
    manChunk.allowCompress = true;
    manChunk.sha256 = CudocV2Storage::ComputeSha256Hex(manChunk.rawBytes.data(), manChunk.rawBytes.size());
    chunks.push_back(std::move(manChunk));

    return chunks;
}

bool ReadWholeFile(const std::wstring& path, std::vector<std::uint8_t>& out, std::string* outErr) {
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = "No se pudo abrir archivo: " + WideToUtf8(path);
        return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 1024ll * 1024ll * 1024ll) {
        CloseHandle(h);
        if (outErr) *outErr = "Tamano de archivo invalido.";
        return false;
    }
    out.resize(static_cast<std::size_t>(sz.QuadPart));
    std::size_t total = 0;
    while (total < out.size()) {
        const DWORD want = static_cast<DWORD>((std::min<std::size_t>)(out.size() - total, 16u * 1024u * 1024u));
        DWORD got = 0;
        if (!ReadFile(h, out.data() + total, want, &got, nullptr) || got == 0) {
            CloseHandle(h);
            if (outErr) *outErr = "Error leyendo archivo .cudoc v2.";
            return false;
        }
        total += got;
    }
    CloseHandle(h);
    return true;
#else
    std::ifstream ifs(WideToUtf8(path), std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        if (outErr) *outErr = "No se pudo abrir archivo.";
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return static_cast<bool>(ifs);
#endif
}

bool WriteFullAtomicFile(const std::wstring& path, const std::vector<std::uint8_t>& bytes, std::string* outErr) {
    const std::wstring tmpPath = path + L".tmp";
#ifdef _WIN32
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = "No se pudo crear archivo temporal .cudoc v2.";
        return false;
    }
    std::size_t written = 0;
    while (written < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>((std::min<std::size_t>)(bytes.size() - written, 16u * 1024u * 1024u));
        DWORD did = 0;
        if (!WriteFile(h, bytes.data() + written, chunk, &did, nullptr) || did != chunk) {
            CloseHandle(h);
            DeleteFileW(tmpPath.c_str());
            if (outErr) *outErr = "Error escribiendo archivo .cudoc v2.";
            return false;
        }
        written += did;
    }
    if (!FlushFileBuffers(h)) {
        CloseHandle(h);
        DeleteFileW(tmpPath.c_str());
        if (outErr) *outErr = "Error vaciando buffers en disco para archivo .cudoc v2.";
        return false;
    }
    CloseHandle(h);
    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        if (outErr) *outErr = "Error renombrando archivo .cudoc v2.";
        return false;
    }
    return true;
#else
    const std::string tmpUtf8 = WideToUtf8(tmpPath);
    const std::string dstUtf8 = WideToUtf8(path);
    const int fd = ::open(tmpUtf8.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        if (outErr) *outErr = "No se pudo crear archivo temporal .cudoc v2.";
        return false;
    }
    std::size_t written = 0;
    while (written < bytes.size()) {
        const std::size_t chunk = (std::min<std::size_t>)(bytes.size() - written, 16u * 1024u * 1024u);
        const ssize_t did = ::write(fd, bytes.data() + written, chunk);
        if (did <= 0) {
            ::close(fd);
            std::remove(tmpUtf8.c_str());
            if (outErr) *outErr = "Error escribiendo archivo .cudoc v2.";
            return false;
        }
        written += static_cast<std::size_t>(did);
    }
    if (::fsync(fd) != 0) {
        ::close(fd);
        std::remove(tmpUtf8.c_str());
        if (outErr) *outErr = "Error fsync en archivo .cudoc v2.";
        return false;
    }
    if (::close(fd) != 0) {
        std::remove(tmpUtf8.c_str());
        if (outErr) *outErr = "Error cerrando archivo temporal .cudoc v2.";
        return false;
    }
    if (std::rename(tmpUtf8.c_str(), dstUtf8.c_str()) != 0) {
        std::remove(tmpUtf8.c_str());
        if (outErr) *outErr = "Error renombrando archivo .cudoc v2.";
        return false;
    }
    return true;
#endif
}

DocColor ArgbToDocColor(std::uint32_t argb) noexcept {
    return DocColor::RGBA(
        static_cast<std::uint8_t>((argb >> 16) & 0xFFu),
        static_cast<std::uint8_t>((argb >> 8) & 0xFFu),
        static_cast<std::uint8_t>(argb & 0xFFu),
        static_cast<std::uint8_t>((argb >> 24) & 0xFFu));
}

PaperPattern PautaToPaperPattern(tinta::Pauta p) noexcept {
    switch (p) {
    case tinta::Pauta::Rayado:          return PaperPattern::Ruled;
    case tinta::Pauta::Cuadricula:      return PaperPattern::Grid;
    case tinta::Pauta::Puntos:          return PaperPattern::Dots;
    case tinta::Pauta::Milimetrico:
    case tinta::Pauta::Ingenieria:      return PaperPattern::Millimeter;
    case tinta::Pauta::Isometrico:      return PaperPattern::Isometric;
    case tinta::Pauta::Logaritmico:
    case tinta::Pauta::SemiLogaritmico: return PaperPattern::LogLog;
    case tinta::Pauta::Polar:           return PaperPattern::Polar;
    case tinta::Pauta::Smith:           return PaperPattern::SmithChart;
    case tinta::Pauta::Cornell:         return PaperPattern::Cornell;
    case tinta::Pauta::Pentagrama:      return PaperPattern::MusicStaff;
    default:                            return PaperPattern::Plain;
    }
}

} // namespace

bool CudocV2Storage::IsCudocV2Buffer(const std::uint8_t* bytes, std::size_t size) noexcept {
    return bytes != nullptr && size >= sizeof(SuperblockV2) && std::memcmp(bytes, kMagic, 8) == 0;
}

bool CudocV2Storage::IsCudocV2File(const std::wstring& path) {
    std::ifstream ifs(
#ifdef _WIN32
        path,
#else
        WideToUtf8(path),
#endif
        std::ios::binary);
    if (!ifs.is_open()) return false;
    std::uint8_t hdr[8]{};
    ifs.read(reinterpret_cast<char*>(hdr), 8);
    return ifs.gcount() == 8 && std::memcmp(hdr, kMagic, 8) == 0;
}

std::uint32_t CudocV2Storage::ComputeCrc32(const std::uint8_t* data, std::size_t len) noexcept {
    uLong c = ::crc32(0L, Z_NULL, 0);
    if (data && len > 0) {
        std::size_t off = 0;
        while (off < len) {
            const uInt chunk = static_cast<uInt>((std::min<std::size_t>)(len - off, 16u * 1024u * 1024u));
            c = ::crc32(c, data + off, chunk);
            off += chunk;
        }
    }
    return static_cast<std::uint32_t>(c);
}

std::string CudocV2Storage::ComputeSha256Hex(const std::uint8_t* data, std::size_t len) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            bool ok = true;
            if (len > 0 && data) {
                ok = (BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0);
            }
            std::array<std::uint8_t, 32> digest{};
            if (ok && BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0) {
                BCryptDestroyHash(hHash);
                BCryptCloseAlgorithmProvider(hAlg, 0);
                char hex[65]{};
                for (std::size_t i = 0; i < 32; ++i) {
                    std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
                }
                return std::string(hex, 64);
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
#endif
    return Sha256PureCpp(data, len);
}

bool CudocV2Storage::SerializeToBytes(
    const DocumentModel& doc,
    std::vector<std::uint8_t>& outBytes,
    CudocV2SaveStats* outStats,
    std::string* outErr)
{
    const auto t0 = std::chrono::steady_clock::now();
    try {
        std::size_t dedup = 0;
        const auto chunks = BuildLogicalChunks(doc, dedup);

        outBytes.clear();
        outBytes.resize(sizeof(SuperblockV2), 0u);
        std::map<std::string, DirectoryEntry> dir;
        for (const auto& ch : chunks) {
            DirectoryEntry de{};
            AppendChunkFrame(ch, outBytes.size(), outBytes, de);
            dir[ch.key] = std::move(de);
        }

        const std::vector<std::uint8_t> dirBytes = SerializeDirectoryBytes(dir);
        const std::uint64_t dirOffset = outBytes.size();
        outBytes.insert(outBytes.end(), dirBytes.begin(), dirBytes.end());

        SuperblockV2 sb{};
        std::memcpy(sb.magic, kMagic, 8);
        sb.version = kFormatVersion;
        sb.flags = 0u;
        sb.directoryOffset = dirOffset;
        sb.directoryLength = dirBytes.size();
        sb.generation = 1u;
        sb.contentLength = outBytes.size();
        sb.directoryCrc32 = ComputeCrc32(dirBytes.data(), dirBytes.size());
        sb.headerCrc32 = ComputeSuperblockHeaderCrc(sb);
        std::memcpy(outBytes.data(), &sb, sizeof(SuperblockV2));

        if (outStats) {
            outStats->incrementalUsed = false;
            outStats->generation = sb.generation;
            outStats->chunksTotal = chunks.size();
            outStats->chunksWritten = chunks.size();
            outStats->chunksReused = 0;
            outStats->blobsDeduplicated = dedup;
            outStats->bytesAppended = outBytes.size();
            outStats->finalFileBytes = outBytes.size();
            outStats->elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        return true;
    } catch (const std::exception& ex) {
        if (outErr) *outErr = ex.what();
        return false;
    }
}

bool CudocV2Storage::DeserializeFromBytes(
    const std::uint8_t* bytes,
    std::size_t size,
    DocumentModel& outDoc,
    std::string* outErr)
{
    if (!bytes || size < sizeof(SuperblockV2)) {
        if (outErr) *outErr = "Buffer .cudoc v2 demasiado corto.";
        return false;
    }
    SuperblockV2 sb{};
    std::memcpy(&sb, bytes, sizeof(SuperblockV2));
    if (!ValidateSuperblock(sb, size, outErr)) return false;

    std::map<std::string, DirectoryEntry> dir;
    if (!ParseDirectoryBytes(bytes + sb.directoryOffset, static_cast<std::size_t>(sb.directoryLength), sb.directoryCrc32, dir, outErr)) {
        return false;
    }

    auto readChunkJson = [&](const std::string& key, json& outJ) -> bool {
        auto it = dir.find(key);
        if (it == dir.end()) {
            if (outErr) *outErr = "Falta chunk obligatorio: " + key;
            return false;
        }
        std::vector<std::uint8_t> raw;
        if (!ReadChunkFromBuffer(bytes, size, key, it->second, raw, outErr)) return false;
        try {
            outJ = json::parse(raw.begin(), raw.end());
            return true;
        } catch (const std::exception& ex) {
            if (outErr) *outErr = "JSON invalido en chunk '" + key + "': " + ex.what();
            return false;
        }
    };

    try {
        json man;
        if (!readChunkJson("manifest", man)) return false;

        // Read all referenced blobs by SHA-256
        std::unordered_map<std::string, std::vector<std::uint8_t>> shaBlobs;
        for (const auto& [k, de] : dir) {
            if (k.rfind("blob/", 0) == 0) {
                const std::string sha = k.substr(5);
                std::vector<std::uint8_t> raw;
                if (!ReadChunkFromBuffer(bytes, size, k, de, raw, outErr)) return false;
                shaBlobs.emplace(sha, std::move(raw));
            }
        }

        DocumentModel tempDoc;
        tempDoc.ResetToBlank(static_cast<DocumentMode>(std::clamp(man.value("mode", 0), 0, 1)));
        tempDoc.MutablePages().clear();
        if (const std::string uuid = man.value("documentUuid", ""); !uuid.empty()) {
            tempDoc.SetDocumentUuid(uuid);
        }
        tempDoc.SetTitle(man.value("title", "Sin t\xC3\xADtulo"));
        tempDoc.SetDoublePageSpread(man.value("doublePageSpread", false));

        // Named assets
        if (man.contains("assetKeyToSha") && man["assetKeyToSha"].is_object()) {
            for (auto it = man["assetKeyToSha"].begin(); it != man["assetKeyToSha"].end(); ++it) {
                if (!it.value().is_string()) continue;
                const std::string sha = it.value().get<std::string>();
                auto bit = shaBlobs.find(sha);
                if (bit != shaBlobs.end()) {
                    tempDoc.SetNamedAsset(it.key(), bit->second);
                }
            }
        }

        // Pages
        if (man.contains("pageOrder") && man["pageOrder"].is_array()) {
            for (const auto& pk : man["pageOrder"]) {
                if (!pk.is_string()) continue;
                json pj;
                if (!readChunkJson(pk.get<std::string>(), pj)) return false;
                tempDoc.MutablePages().push_back(DeserializePageV2(pj, shaBlobs));
            }
        }

        // Canvas
        if (dir.find("canvas") != dir.end()) {
            json cj;
            if (!readChunkJson("canvas", cj)) return false;
            tempDoc.SetCanvasBackground(static_cast<PaperPattern>(std::clamp(cj.value("canvasBackground", 2), 0, 10)));
            if (cj.contains("objects") && cj["objects"].is_array()) {
                for (const auto& oj : cj["objects"]) {
                    tempDoc.AddCanvasObject(DeserializeObjectV2(oj, shaBlobs));
                }
            }
        }

        // Extensions
        if (man.contains("extensionKeys") && man["extensionKeys"].is_array()) {
            for (const auto& ek : man["extensionKeys"]) {
                if (!ek.is_string()) continue;
                const std::string extName = ek.get<std::string>();
                const std::string chunkKey = "ext/" + extName;
                auto it = dir.find(chunkKey);
                if (it != dir.end()) {
                    std::vector<std::uint8_t> raw;
                    if (!ReadChunkFromBuffer(bytes, size, chunkKey, it->second, raw, outErr)) return false;
                    tempDoc.SetExtensionPayload(extName, std::string(raw.begin(), raw.end()));
                }
            }
        }

        // CRDT OpLog
        if (dir.find("crdt/oplog") != dir.end()) {
            json opj;
            if (!readChunkJson("crdt/oplog", opj)) return false;
            std::vector<CrdtOpRecord> ops;
            if (opj.contains("ops") && opj["ops"].is_array()) {
                for (const auto& o : opj["ops"]) {
                    CrdtOpRecord r{};
                    r.seq = o.value("seq", std::uint64_t{ 0 });
                    r.lamportClock = o.value("lamport", std::uint64_t{ 0 });
                    r.actorIdUtf8 = o.value("actor", "");
                    r.objectUuid = o.value("objectUuid", "");
                    r.opKindUtf8 = o.value("opKind", "");
                    r.payloadJsonUtf8 = o.value("payload", "");
                    ops.push_back(std::move(r));
                }
            }
            tempDoc.SetCrdtOps(std::move(ops));
        }

        // Layers
        if (man.contains("layers") && man["layers"].is_array()) {
            std::vector<LayerModel> layers;
            for (const auto& lj : man["layers"]) {
                LayerModel l{};
                l.id = lj.value("id", std::uint64_t{ 1 });
                l.nameUtf8 = lj.value("name", "Capa");
                l.visible = lj.value("visible", true);
                l.locked = lj.value("locked", false);
                l.includeInExport = lj.value("includeInExport", true);
                l.opacity = lj.value("opacity", 1.0);
                layers.push_back(std::move(l));
            }
            if (!layers.empty()) tempDoc.SetLayers(std::move(layers));
        }
        tempDoc.SetActiveLayerId(man.value("activeLayerId", std::uint64_t{ 1 }));

        // InkLinks, CollapsedRanges, Bookmarks, Attachments
        if (man.contains("inkLinks") && man["inkLinks"].is_array()) {
            std::vector<InkLink> links;
            for (const auto& ilj : man["inkLinks"]) {
                InkLink il{};
                il.id = ilj.value("id", std::uint64_t{ 0 });
                il.sourceDocPathUtf8 = ilj.value("sourceDocPath", "");
                il.sourcePageIndex0 = ilj.value("sourcePage0", 0);
                if (ilj.contains("sourceRect") && ilj["sourceRect"].is_array() && ilj["sourceRect"].size() >= 4) {
                    il.sourceRectNorm.left = ilj["sourceRect"][0].get<double>();
                    il.sourceRectNorm.top = ilj["sourceRect"][1].get<double>();
                    il.sourceRectNorm.right = ilj["sourceRect"][2].get<double>();
                    il.sourceRectNorm.bottom = ilj["sourceRect"][3].get<double>();
                }
                il.targetIsCanvas = ilj.value("targetIsCanvas", true);
                il.targetPageIndex0 = ilj.value("targetPage0", 0);
                il.targetObjectId = ilj.value("targetObjectId", std::uint64_t{ 0 });
                il.labelUtf8 = ilj.value("label", "");
                links.push_back(std::move(il));
            }
            tempDoc.SetInkLinks(std::move(links));
        }
        if (man.contains("collapsedRanges") && man["collapsedRanges"].is_array()) {
            std::vector<CollapsedPageRange> cols;
            for (const auto& cj : man["collapsedRanges"]) {
                cols.push_back({ cj.value("start", 0), cj.value("end", 0), cj.value("collapsed", true) });
            }
            tempDoc.SetCollapsedRanges(std::move(cols));
        }
        if (man.contains("bookmarks") && man["bookmarks"].is_array()) {
            std::vector<DocumentBookmark> bms;
            for (const auto& bj : man["bookmarks"]) {
                bms.push_back({ bj.value("id", std::uint64_t{ 0 }), bj.value("title", ""), bj.value("pageIndex", std::size_t{ 0 }),
                                bj.value("worldY", 0.0), bj.value("level", 0) });
            }
            tempDoc.SetBookmarks(std::move(bms));
        }
        if (man.contains("attachments") && man["attachments"].is_array()) {
            std::vector<EmbeddedAttachment> atts;
            for (const auto& aj : man["attachments"]) {
                atts.push_back({ aj.value("filename", ""), aj.value("mimeType", ""), aj.value("assetKey", ""), aj.value("sizeBytes", std::size_t{ 0 }) });
            }
            tempDoc.SetAttachments(std::move(atts));
        }

        if (man.contains("counters") && man["counters"].is_object()) {
            const auto& c = man["counters"];
            tempDoc.RestoreCounters(
                c.value("nextObjectId", std::uint64_t{ 0 }),
                c.value("nextPageId", std::uint64_t{ 0 }),
                c.value("nextZOrder", std::uint64_t{ 0 }),
                c.value("nextAssetSeq", std::uint64_t{ 0 }));
        }
        tempDoc.RebuildLayout();
        tempDoc.SetDirty(false);
        outDoc = std::move(tempDoc);
        return true;
    } catch (const std::exception& ex) {
        if (outErr) *outErr = ex.what();
        return false;
    }
}

bool CudocV2Storage::SaveIncremental(
    const std::wstring& path,
    DocumentModel& doc,
    CudocV2SaveStats* outStats,
    std::string* outErr)
{
    const auto t0 = std::chrono::steady_clock::now();

    // Check if an existing valid .cudoc v2 file is present to perform true append-only incremental save
#ifdef _WIN32
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER fileSz{};
        SuperblockV2 oldSb{};
        DWORD got = 0;
        bool canIncremental = false;
        std::map<std::string, DirectoryEntry> oldDir;

        if (GetFileSizeEx(hFile, &fileSz) && fileSz.QuadPart >= static_cast<LONGLONG>(sizeof(SuperblockV2)) &&
            ReadFile(hFile, &oldSb, sizeof(SuperblockV2), &got, nullptr) && got == sizeof(SuperblockV2) &&
            ValidateSuperblock(oldSb, static_cast<std::uint64_t>(fileSz.QuadPart), nullptr))
        {
            LARGE_INTEGER seekPos{};
            seekPos.QuadPart = static_cast<LONGLONG>(oldSb.directoryOffset);
            std::vector<std::uint8_t> oldDirBytes(static_cast<std::size_t>(oldSb.directoryLength));
            DWORD dirGot = 0;
            if (SetFilePointerEx(hFile, seekPos, nullptr, FILE_BEGIN) &&
                ReadFile(hFile, oldDirBytes.data(), static_cast<DWORD>(oldDirBytes.size()), &dirGot, nullptr) &&
                dirGot == oldDirBytes.size() &&
                ParseDirectoryBytes(oldDirBytes.data(), oldDirBytes.size(), oldSb.directoryCrc32, oldDir, nullptr))
            {
                canIncremental = true;
            }
        }

        if (canIncremental) {
            std::size_t dedup = 0;
            const auto logical = BuildLogicalChunks(doc, dedup);

            // Build lookup by SHA-256 AND by chunk key for zero-copy reuse!
            std::unordered_map<std::string, DirectoryEntry> oldBySha;
            for (const auto& [k, de] : oldDir) {
                if (!de.sha256.empty() && de.offset + de.frameBytes <= oldSb.contentLength) {
                    oldBySha.emplace(de.sha256, de);
                }
            }

            std::vector<std::uint8_t> appendBuf;
            std::map<std::string, DirectoryEntry> newDir;
            std::uint64_t writeCursor = oldSb.contentLength;
            std::size_t reused = 0;
            std::size_t written = 0;

            for (const auto& ch : logical) {
                auto keyIt = oldDir.find(ch.key);
                if (keyIt != oldDir.end() && keyIt->second.sha256 == ch.sha256 &&
                    keyIt->second.offset + keyIt->second.frameBytes <= oldSb.contentLength)
                {
                    newDir[ch.key] = keyIt->second;
                    ++reused;
                    continue;
                }
                // For blobs, reuse by identical SHA-256 even if referenced under another key
                if (ch.type == CudocV2ChunkType::Blob) {
                    auto shaIt = oldBySha.find(ch.sha256);
                    if (shaIt != oldBySha.end()) {
                        newDir[ch.key] = shaIt->second;
                        ++reused;
                        continue;
                    }
                }
                DirectoryEntry de{};
                AppendChunkFrame(ch, writeCursor, appendBuf, de);
                writeCursor += de.frameBytes;
                newDir[ch.key] = std::move(de);
                ++written;
            }

            const std::vector<std::uint8_t> newDirBytes = SerializeDirectoryBytes(newDir);
            const std::uint64_t newDirOffset = writeCursor;
            appendBuf.insert(appendBuf.end(), newDirBytes.begin(), newDirBytes.end());
            const std::uint64_t newContentLen = newDirOffset + newDirBytes.size();

            LARGE_INTEGER appendPos{};
            appendPos.QuadPart = static_cast<LONGLONG>(oldSb.contentLength);
            bool writeOk = SetFilePointerEx(hFile, appendPos, nullptr, FILE_BEGIN) != 0;
            std::size_t off = 0;
            while (writeOk && off < appendBuf.size()) {
                const DWORD chunk = static_cast<DWORD>((std::min<std::size_t>)(appendBuf.size() - off, 16u * 1024u * 1024u));
                DWORD did = 0;
                if (!WriteFile(hFile, appendBuf.data() + off, chunk, &did, nullptr) || did != chunk) {
                    writeOk = false;
                }
                off += did;
            }
            if (writeOk && FlushFileBuffers(hFile)) {
                SuperblockV2 newSb = oldSb;
                newSb.directoryOffset = newDirOffset;
                newSb.directoryLength = newDirBytes.size();
                newSb.generation = oldSb.generation + 1u;
                newSb.contentLength = newContentLen;
                newSb.directoryCrc32 = ComputeCrc32(newDirBytes.data(), newDirBytes.size());
                newSb.headerCrc32 = ComputeSuperblockHeaderCrc(newSb);

                LARGE_INTEGER zero{};
                DWORD sbDid = 0;
                if (SetFilePointerEx(hFile, zero, nullptr, FILE_BEGIN) &&
                    WriteFile(hFile, &newSb, sizeof(SuperblockV2), &sbDid, nullptr) && sbDid == sizeof(SuperblockV2) &&
                    FlushFileBuffers(hFile))
                {
                    CloseHandle(hFile);
                    doc.SetDirty(false);
                    if (outStats) {
                        outStats->incrementalUsed = true;
                        outStats->generation = newSb.generation;
                        outStats->chunksTotal = logical.size();
                        outStats->chunksWritten = written;
                        outStats->chunksReused = reused;
                        outStats->blobsDeduplicated = dedup;
                        outStats->bytesAppended = appendBuf.size();
                        outStats->finalFileBytes = newContentLen;
                        outStats->elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    }
                    return true;
                }
            } else {
                LARGE_INTEGER revertPos{};
                revertPos.QuadPart = static_cast<LONGLONG>(oldSb.contentLength);
                if (SetFilePointerEx(hFile, revertPos, nullptr, FILE_BEGIN)) {
                    SetEndOfFile(hFile);
                }
            }
        }
        CloseHandle(hFile);
    }
#endif

    // Initial full atomic write (first save or replacing v1 file)
    std::vector<std::uint8_t> fullBytes;
    if (!SerializeToBytes(doc, fullBytes, outStats, outErr)) return false;
    if (!WriteFullAtomicFile(path, fullBytes, outErr)) return false;
    doc.SetDirty(false);
    if (outStats) {
        outStats->elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    return true;
}

bool CudocV2Storage::CompactFile(
    const std::wstring& path,
    CudocV2SaveStats* outStats,
    std::string* outErr)
{
    DocumentModel doc;
    if (!LoadFromFile(path, doc, outErr)) return false;
    std::vector<std::uint8_t> cleanBytes;
    if (!SerializeToBytes(doc, cleanBytes, outStats, outErr)) return false;
    return WriteFullAtomicFile(path, cleanBytes, outErr);
}

bool CudocV2Storage::LoadFromFile(
    const std::wstring& path,
    DocumentModel& outDoc,
    std::string* outErr)
{
    std::vector<std::uint8_t> bytes;
    if (!ReadWholeFile(path, bytes, outErr)) return false;
    return DeserializeFromBytes(bytes.data(), bytes.size(), outDoc, outErr);
}

CudocV2Inspection CudocV2Storage::InspectBytes(const std::uint8_t* bytes, std::size_t size) {
    CudocV2Inspection info{};
    if (!bytes || size < sizeof(SuperblockV2)) {
        info.errorUtf8 = "Buffer menor a 64 bytes.";
        return info;
    }
    SuperblockV2 sb{};
    std::memcpy(&sb, bytes, sizeof(SuperblockV2));
    if (!ValidateSuperblock(sb, size, &info.errorUtf8)) return info;

    std::map<std::string, DirectoryEntry> dir;
    if (!ParseDirectoryBytes(bytes + sb.directoryOffset, static_cast<std::size_t>(sb.directoryLength), sb.directoryCrc32, dir, &info.errorUtf8)) {
        return info;
    }

    info.valid = true;
    info.version = sb.version;
    info.generation = sb.generation;
    info.contentLength = sb.contentLength;
    info.chunkCount = dir.size();

    std::uint64_t liveBytes = sizeof(SuperblockV2) + sb.directoryLength;
    for (const auto& [k, de] : dir) {
        liveBytes += de.frameBytes;
        if (de.type == static_cast<std::uint32_t>(CudocV2ChunkType::Page)) ++info.pageChunkCount;
        else if (de.type == static_cast<std::uint32_t>(CudocV2ChunkType::Blob)) ++info.blobChunkCount;
    }
    info.deadBytesEstimate = (sb.contentLength > liveBytes) ? static_cast<std::size_t>(sb.contentLength - liveBytes) : 0u;
    return info;
}

CudocV2Inspection CudocV2Storage::InspectFile(const std::wstring& path) {
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!ReadWholeFile(path, bytes, &err)) {
        CudocV2Inspection info{};
        info.errorUtf8 = err;
        return info;
    }
    return InspectBytes(bytes.data(), bytes.size());
}

bool CudocV2Storage::MigrateFromV1Bytes(
    const std::uint8_t* v1Bytes,
    std::size_t v1Size,
    DocumentModel& outDoc,
    std::vector<std::uint8_t>* outV2Bytes,
    std::string* outErr)
{
    if (!CudocStorage::DeserializeFromBytes(v1Bytes, v1Size, outDoc, outErr)) return false;
    if (outV2Bytes) {
        return SerializeToBytes(outDoc, *outV2Bytes, nullptr, outErr);
    }
    return true;
}

bool CudocV2Storage::MigrateFromTintaBytes(
    const std::uint8_t* tintaBytes,
    std::size_t tintaSize,
    DocumentModel& outDoc,
    std::vector<std::uint8_t>* outV2Bytes,
    std::string* outErr)
{
    if (!tintaBytes || tintaSize == 0) {
        if (outErr) *outErr = "Buffer .tinta vacio.";
        return false;
    }
    tinta::Documento tdoc;
    std::vector<std::uint8_t> buf(tintaBytes, tintaBytes + tintaSize);
    if (!tinta::Deserializar(buf, &tdoc)) {
        if (outErr) *outErr = tinta::UltimoErrorArchivo() ? tinta::UltimoErrorArchivo() : "Error deserializando .tinta.";
        return false;
    }

    DocumentModel doc;
    doc.ResetToBlank(DocumentMode::PaginatedPdf);
    doc.MutablePages().clear();
    if (!tdoc.id.empty()) doc.SetDocumentUuid(tdoc.id);
    doc.SetTitle(tdoc.titulo.empty() ? "Cuaderno importado" : tdoc.titulo);

    // Scale factor: tinta_core logical pixels are 150 dpi (1240 ≈ A4 595 pt)
    constexpr double kPxToPt = 72.0 / 150.0;

    for (const auto& cuad : tdoc.cuadernos) {
        for (const auto& sec : cuad.secciones) {
            for (const auto& tpg : sec.paginas) {
                PageModel pg{};
                pg.pageId = doc.AllocatePageId();
                pg.widthPt = static_cast<double>(tpg.ancho) * kPxToPt;
                pg.heightPt = static_cast<double>(tpg.alto) * kPxToPt;
                pg.rotationDeg = (tpg.orientacion == tinta::OrientacionPagina::Horizontal) ? 90 : 0;
                pg.background = PautaToPaperPattern(tpg.papel.pauta);
                pg.widthExtent = tpg.limites.ancho_infinito ? PageExtentMode::Infinite : PageExtentMode::Fixed;
                pg.heightExtent = tpg.limites.alto_infinito ? PageExtentMode::Infinite : PageExtentMode::Fixed;
                pg.paperPresetIdUtf8 = "Custom";
                pg.extentUnitUtf8 = "pt";
                pg.pageTitleUtf8 = tpg.titulo;
                pg.sectionNameUtf8 = sec.titulo;
                pg.sourcePageIndex0 = (tpg.pagina_pdf >= 0) ? tpg.pagina_pdf : 0;

                // 1. Strokes (preserving exact geometry, pressure, tilt, timestamps, collaboration IDs)
                for (const auto& tr : tpg.trazos) {
                    AnnotationObject obj{};
                    obj.id = doc.AllocateObjectId();
                    obj.zOrder = doc.AllocateZOrder();
                    obj.kind = ObjectKind::InkStroke;
                    obj.stableUuid = tr.id_colaboracion;
                    obj.strokeColor = ArgbToDocColor(tr.color_argb);
                    obj.strokeWidth = static_cast<double>(tr.ancho_base) * kPxToPt;
                    obj.isHighlighter = tr.resaltador;
                    obj.penStyle = tr.resaltador ? InkPenStyle::Highlighter
                        : (tr.estilo.textura == 1 ? InkPenStyle::Pencil
                           : (tr.estilo.textura == 2 ? InkPenStyle::Brush : InkPenStyle::Fountain));
                    obj.stabilization = static_cast<double>(tr.estilo.estabilizacion);
                    obj.opacity = static_cast<double>(tr.estilo.opacidad);
                    obj.inkPoints.reserve(tr.muestras.size());
                    for (const auto& m : tr.muestras) {
                        InkPoint ip{};
                        ip.x = static_cast<double>(m.posicion.x) * kPxToPt;
                        ip.y = static_cast<double>(m.posicion.y) * kPxToPt;
                        ip.pressure = m.tiene_presion() ? m.presion : 0.5f;
                        ip.tiltXDeg = m.inclinacion_x * 57.2957795f;
                        ip.tiltYDeg = m.inclinacion_y * 57.2957795f;
                        ip.timestampMs = (m.tiempo_qpc > 0) ? static_cast<std::uint64_t>(m.tiempo_qpc / 10000) : 0ull;
                        obj.inkPoints.push_back(ip);
                    }
                    obj.RecomputeBounds();
                    pg.objects.push_back(std::move(obj));
                }

                // 2. TextBoxes
                for (const auto& tx : tpg.textos) {
                    AnnotationObject obj{};
                    obj.id = doc.AllocateObjectId();
                    obj.zOrder = doc.AllocateZOrder();
                    obj.kind = ObjectKind::TextBox;
                    obj.stableUuid = tx.id;
                    obj.textUtf8 = tx.texto;
                    obj.bounds = {
                        static_cast<double>(tx.marco.x) * kPxToPt,
                        static_cast<double>(tx.marco.y) * kPxToPt,
                        static_cast<double>(tx.marco.ancho) * kPxToPt,
                        static_cast<double>(tx.marco.alto) * kPxToPt
                    };
                    obj.rotationDeg = static_cast<double>(tx.rotacion);
                    obj.fontFamilyUtf8 = tx.estilo.familia.empty() ? "Segoe UI" : tx.estilo.familia;
                    obj.fontSizePt = static_cast<double>(tx.estilo.tamano) * kPxToPt;
                    obj.bold = tx.estilo.negrita;
                    obj.italic = tx.estilo.cursiva;
                    obj.underline = tx.estilo.subrayado;
                    obj.strokeColor = ArgbToDocColor(tx.estilo.color_argb);
                    pg.objects.push_back(std::move(obj));
                }

                // 3. Media (images/video/audio with non-destructive crop & rotation)
                for (const auto& med : tpg.medios) {
                    AnnotationObject obj{};
                    obj.id = doc.AllocateObjectId();
                    obj.zOrder = doc.AllocateZOrder();
                    obj.stableUuid = med.id;
                    obj.assetSha256 = med.hash;
                    obj.assetKey = med.hash.empty() ? med.nombre_original : ("sha256:" + med.hash);
                    obj.captionUtf8 = med.nombre_original;
                    obj.bounds = {
                        static_cast<double>(med.marco.x) * kPxToPt,
                        static_cast<double>(med.marco.y) * kPxToPt,
                        static_cast<double>(med.marco.ancho) * kPxToPt,
                        static_cast<double>(med.marco.alto) * kPxToPt
                    };
                    obj.rotationDeg = static_cast<double>(med.rotacion);
                    obj.opacity = static_cast<double>(med.opacidad);
                    obj.imageCrop.left = static_cast<double>(med.recorte_x);
                    obj.imageCrop.top = static_cast<double>(med.recorte_y);
                    obj.imageCrop.right = static_cast<double>(med.recorte_x + med.recorte_ancho);
                    obj.imageCrop.bottom = static_cast<double>(med.recorte_y + med.recorte_alto);
                    obj.imageCrop.Clamp();
                    if (med.tipo == tinta::TipoMedio::Audio) {
                        obj.kind = ObjectKind::AudioClip;
                        obj.audioAssetKey = obj.assetKey;
                    } else if (med.tipo == tinta::TipoMedio::Video) {
                        obj.kind = ObjectKind::VideoClip;
                        obj.videoAssetKey = obj.assetKey;
                        obj.videoPositionMs = static_cast<std::uint64_t>((std::max)(0.0, med.segundo_inicio * 1000.0));
                    } else if (med.tipo == tinta::TipoMedio::Pdf) {
                        obj.kind = ObjectKind::PdfCard;
                        obj.pdfSourcePageIndex0 = med.pagina_fuente;
                    } else {
                        obj.kind = ObjectKind::Image;
                    }
                    pg.objects.push_back(std::move(obj));
                }

                // 4. Page sticky notes -> TextBox with note fill color + anchored strokes
                for (const auto& nota : tpg.notas) {
                    AnnotationObject noteObj{};
                    noteObj.id = doc.AllocateObjectId();
                    noteObj.zOrder = doc.AllocateZOrder();
                    noteObj.kind = ObjectKind::TextBox;
                    noteObj.stableUuid = nota.id;
                    noteObj.textUtf8 = nota.texto;
                    noteObj.fillColor = ArgbToDocColor(nota.color_argb);
                    noteObj.strokeColor = ArgbToDocColor(nota.estilo.color_argb);
                    noteObj.bounds = {
                        static_cast<double>(nota.posicion.x) * kPxToPt,
                        static_cast<double>(nota.posicion.y) * kPxToPt,
                        static_cast<double>(nota.ancho) * kPxToPt,
                        static_cast<double>(nota.alto) * kPxToPt
                    };
                    noteObj.tags.push_back("#nota_fija");
                    const std::uint64_t noteId = noteObj.id;
                    pg.objects.push_back(std::move(noteObj));

                    for (const auto& ntr : nota.trazos) {
                        AnnotationObject stObj{};
                        stObj.id = doc.AllocateObjectId();
                        stObj.zOrder = doc.AllocateZOrder();
                        stObj.kind = ObjectKind::InkStroke;
                        stObj.anchorObjectId = noteId;
                        stObj.strokeColor = ArgbToDocColor(ntr.color_argb);
                        stObj.strokeWidth = static_cast<double>(ntr.ancho_base) * kPxToPt;
                        for (const auto& m : ntr.muestras) {
                            stObj.inkPoints.push_back({ static_cast<double>(m.posicion.x) * kPxToPt,
                                                        static_cast<double>(m.posicion.y) * kPxToPt,
                                                        m.tiene_presion() ? m.presion : 0.5f, 0.0f, 0.0f, 0ull });
                        }
                        stObj.RecomputeBounds();
                        pg.objects.push_back(std::move(stObj));
                    }
                }

                doc.MutablePages().push_back(std::move(pg));
            }
        }
    }

    if (doc.Pages().empty()) {
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle(tdoc.titulo.empty() ? "Cuaderno importado" : tdoc.titulo);
    }
    doc.RebuildLayout();
    doc.SetDirty(false);
    outDoc = std::move(doc);
    if (outV2Bytes) {
        return SerializeToBytes(outDoc, *outV2Bytes, nullptr, outErr);
    }
    return true;
}

bool CudocV2Storage::MigrateFileToV2(
    const std::wstring& inputPath,
    const std::wstring& outputV2Path,
    DocumentModel* outDoc,
    CudocV2SaveStats* outStats,
    std::string* outErr)
{
    std::vector<std::uint8_t> raw;
    if (!ReadWholeFile(inputPath, raw, outErr)) return false;

    DocumentModel doc;
    if (IsCudocV2Buffer(raw.data(), raw.size())) {
        if (!DeserializeFromBytes(raw.data(), raw.size(), doc, outErr)) return false;
    } else if (raw.size() >= 4 && raw[0] == 'P' && raw[1] == 'K') {
        if (!MigrateFromV1Bytes(raw.data(), raw.size(), doc, nullptr, outErr)) return false;
    } else {
        if (!MigrateFromTintaBytes(raw.data(), raw.size(), doc, nullptr, outErr)) return false;
    }

    if (!SaveIncremental(outputV2Path, doc, outStats, outErr)) return false;
    if (outDoc) *outDoc = std::move(doc);
    return true;
}

} // namespace DocStudio
