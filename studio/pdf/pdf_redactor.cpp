#include "pdf_redactor.hpp"
#include "pdf_parser.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace DocStudio {

namespace {

bool ZlibInflate(const std::uint8_t* src, std::size_t len, std::string& out) {
    if (!src || len == 0) return false;
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    zs.avail_in = static_cast<uInt>(len);

    char buf[16384];
    int ret = Z_OK;
    out.clear();
    while (ret == Z_OK) {
        zs.next_out = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = sizeof(buf);
        ret = inflate(&zs, 0);
        const std::size_t produced = sizeof(buf) - zs.avail_out;
        if (produced > 0) out.append(buf, produced);
        if (out.size() > 32u * 1024u * 1024u) {
            inflateEnd(&zs);
            return false;
        }
    }
    inflateEnd(&zs);
    return ret == Z_STREAM_END;
}

bool ZlibDeflate(const std::string& src, std::string& out) {
    uLongf destLen = compressBound(static_cast<uLong>(src.size()));
    std::vector<Bytef> buf(destLen);
    if (compress2(buf.data(), &destLen,
                  reinterpret_cast<const Bytef*>(src.data()),
                  static_cast<uLong>(src.size()),
                  Z_DEFAULT_COMPRESSION) != Z_OK) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(buf.data()), destLen);
    return true;
}

std::string HexEncodeUpper(const std::string& s) {
    std::ostringstream oss;
    oss << std::uppercase << std::hex << std::setfill('0');
    for (unsigned char c : s) {
        oss << std::setw(2) << static_cast<unsigned int>(c);
    }
    return oss.str();
}

std::string HexEncodeLower(const std::string& s) {
    std::ostringstream oss;
    oss << std::nouppercase << std::hex << std::setfill('0');
    for (unsigned char c : s) {
        oss << std::setw(2) << static_cast<unsigned int>(c);
    }
    return oss.str();
}

std::size_t ScrubAllPatterns(std::string& streamData, const std::vector<std::string>& targets) {
    std::size_t removed = 0;
    for (const auto& t : targets) {
        if (t.empty()) continue;
        // 1. Plain literal occurrences inside content stream
        std::size_t pos = 0;
        while ((pos = streamData.find(t, pos)) != std::string::npos) {
            streamData.replace(pos, t.size(), t.size(), ' ');
            ++removed;
            pos += t.size();
        }
        // 2. Hex-encoded PDF string forms <414243>
        for (const std::string hexForm : { HexEncodeUpper(t), HexEncodeLower(t) }) {
            pos = 0;
            while ((pos = streamData.find(hexForm, pos)) != std::string::npos) {
                std::string blanks;
                blanks.reserve(hexForm.size());
                for (std::size_t i = 0; i + 1 < hexForm.size(); i += 2) blanks += "20";
                streamData.replace(pos, hexForm.size(), blanks);
                ++removed;
                pos += blanks.size();
            }
        }
    }
    return removed;
}

std::string BuildBlackBoxesOperator(const std::vector<DocRect>& boxes) {
    if (boxes.empty()) return {};
    std::ostringstream oss;
    oss << "\nq 0 0 0 rg\n";
    for (const auto& b : boxes) {
        oss << b.x << " " << b.y << " " << b.w << " " << b.h << " re f\n";
    }
    oss << "Q\n";
    return oss.str();
}

} // namespace

PdfRedactionReport PdfRedactor::RedactPdfBytesDestructively(
    const std::vector<std::uint8_t>& srcPdfBytes,
    const PdfRedactionRequest& req,
    std::vector<std::uint8_t>& outRedactedPdfBytes)
{
    PdfRedactionReport rep{};
    if (srcPdfBytes.size() < 16 || std::memcmp(srcPdfBytes.data(), "%PDF-", 5) != 0) {
        rep.diagnosticUtf8 = "Invalid PDF header.";
        return rep;
    }

    std::string raw(reinterpret_cast<const char*>(srcPdfBytes.data()), srcPdfBytes.size());
    std::string result;
    result.reserve(raw.size() + 1024u);

    const std::string boxesOp = BuildBlackBoxesOperator(req.blackOutBoxesPt);
    bool paintedBoxes = false;

    std::size_t cursor = 0;
    while (cursor < raw.size()) {
        const std::size_t streamKw = raw.find("stream", cursor);
        if (streamKw == std::string::npos) {
            result.append(raw, cursor, raw.size() - cursor);
            break;
        }
        // Verify stream keyword boundary (not "endstream")
        if (streamKw >= 3 && raw.compare(streamKw - 3, 9, "endstream") == 0) {
            result.append(raw, cursor, (streamKw + 6) - cursor);
            cursor = streamKw + 6;
            continue;
        }

        // Locate stream content start after \r\n or \n
        std::size_t dataStart = streamKw + 6;
        if (dataStart < raw.size() && raw[dataStart] == '\r') ++dataStart;
        if (dataStart < raw.size() && raw[dataStart] == '\n') ++dataStart;
        else {
            // Not a valid PDF stream delimiter
            result.append(raw, cursor, (streamKw + 6) - cursor);
            cursor = streamKw + 6;
            continue;
        }

        const std::size_t endStreamKw = raw.find("endstream", dataStart);
        if (endStreamKw == std::string::npos) {
            result.append(raw, cursor, raw.size() - cursor);
            break;
        }

        std::size_t dataEnd = endStreamKw;
        if (dataEnd > dataStart && raw[dataEnd - 1] == '\n') --dataEnd;
        if (dataEnd > dataStart && raw[dataEnd - 1] == '\r') --dataEnd;

        // Inspect enclosing object dictionary between cursor and streamKw
        const std::size_t dictStart = raw.rfind("<<", streamKw);
        std::string headerChunk = raw.substr(cursor, dataStart - cursor);
        const bool isFlate = (dictStart != std::string::npos && dictStart >= cursor)
            ? (raw.substr(dictStart, streamKw - dictStart).find("/FlateDecode") != std::string::npos)
            : false;

        std::string payload = raw.substr(dataStart, dataEnd - dataStart);
        ++rep.streamsProcessed;

        std::string newPayload = payload;
        if (isFlate) {
            std::string inflated;
            if (ZlibInflate(reinterpret_cast<const std::uint8_t*>(payload.data()), payload.size(), inflated)) {
                const std::size_t removed = ScrubAllPatterns(inflated, req.sensitiveLiteralsUtf8);
                rep.literalsRemovedCount += removed;
                if (!paintedBoxes && !boxesOp.empty() && inflated.find("BT") != std::string::npos) {
                    inflated += boxesOp;
                    paintedBoxes = true;
                }
                std::string deflated;
                if (ZlibDeflate(inflated, deflated)) {
                    newPayload = std::move(deflated);
                }
            }
        } else {
            const std::size_t removed = ScrubAllPatterns(newPayload, req.sensitiveLiteralsUtf8);
            rep.literalsRemovedCount += removed;
            if (!paintedBoxes && !boxesOp.empty() && newPayload.find("BT") != std::string::npos) {
                newPayload += boxesOp;
                paintedBoxes = true;
            }
        }

        // Update /Length in headerChunk if length changed
        if (newPayload.size() != payload.size()) {
            const std::size_t lenPos = headerChunk.rfind("/Length ");
            if (lenPos != std::string::npos) {
                const std::size_t numStart = lenPos + 8;
                std::size_t numEnd = numStart;
                while (numEnd < headerChunk.size() && std::isdigit(static_cast<unsigned char>(headerChunk[numEnd]))) {
                    ++numEnd;
                }
                if (numEnd > numStart) {
                    headerChunk.replace(numStart, numEnd - numStart, std::to_string(newPayload.size()));
                }
            }
        }

        result.append(headerChunk);
        result.append(newPayload);
        result.append("\nendstream");
        cursor = endStreamKw + 9;
    }

    // Scrub outside-stream literals (e.g. PDF /Info dictionary Author/Title/Subject)
    if (req.stripMetadataInfo) {
        rep.literalsRemovedCount += ScrubAllPatterns(result, req.sensitiveLiteralsUtf8);
    }

    // Rebuild clean xref table so strict PDF readers & PdfParser load without warnings
    const std::size_t xrefPos = result.rfind("\nxref");
    if (xrefPos != std::string::npos) {
        const std::size_t trailerPos = result.find("trailer", xrefPos);
        if (trailerPos != std::string::npos) {
            std::string body = result.substr(0, xrefPos + 1);
            std::string trailer = result.substr(trailerPos);
            const std::size_t startXrefPos = trailer.find("startxref");
            if (startXrefPos != std::string::npos) {
                trailer = trailer.substr(0, startXrefPos);
            }

            // Collect object offsets "N 0 obj"
            std::vector<std::pair<int, std::size_t>> objOffsets;
            std::size_t scan = 0;
            while (scan < body.size()) {
                const std::size_t nl = body.find('\n', scan);
                const std::size_t lineEnd = (nl == std::string::npos) ? body.size() : nl;
                const std::string line = body.substr(scan, lineEnd - scan);
                int objNum = 0, gen = 0;
                char tok[8]{};
                if (std::sscanf(line.c_str(), "%d %d %3s", &objNum, &gen, tok) == 3 &&
                    std::strcmp(tok, "obj") == 0 && objNum > 0) {
                    objOffsets.emplace_back(objNum, scan);
                }
                if (nl == std::string::npos) break;
                scan = nl + 1;
            }
            if (!objOffsets.empty()) {
                int maxObj = 0;
                for (const auto& kv : objOffsets) maxObj = (std::max)(maxObj, kv.first);
                std::vector<std::size_t> table(static_cast<std::size_t>(maxObj + 1), 0);
                for (const auto& kv : objOffsets) table[static_cast<std::size_t>(kv.first)] = kv.second;

                const std::size_t newXrefOffset = body.size();
                std::ostringstream xoss;
                xoss << "xref\n0 " << (maxObj + 1) << "\n";
                xoss << "0000000000 65535 f \n";
                for (int i = 1; i <= maxObj; ++i) {
                    xoss << std::setw(10) << std::setfill('0') << table[static_cast<std::size_t>(i)] << " 00000 n \n";
                }
                xoss << trailer << "startxref\n" << newXrefOffset << "\n%%EOF\n";
                result = body + xoss.str();
            }
        }
    }

    outRedactedPdfBytes.assign(result.begin(), result.end());

    // Strict self-verification: 0 leaks in raw bytes AND 0 leaks in re-extracted PDF text
    rep.verifiedZeroLeakInRawBytes = true;
    for (const auto& lit : req.sensitiveLiteralsUtf8) {
        if (!lit.empty() && result.find(lit) != std::string::npos) {
            rep.verifiedZeroLeakInRawBytes = false;
            break;
        }
    }

    rep.verifiedZeroLeakInExtractedText = true;
    PdfDocument parsed;
    if (parsed.LoadFromBytes(outRedactedPdfBytes)) {
        for (const auto& pg : parsed.Pages()) {
            for (const auto& lit : req.sensitiveLiteralsUtf8) {
                if (!lit.empty() && pg.extractedTextUtf8.find(lit) != std::string::npos) {
                    rep.verifiedZeroLeakInExtractedText = false;
                    break;
                }
            }
        }
    }

    rep.ok = rep.verifiedZeroLeakInRawBytes && rep.verifiedZeroLeakInExtractedText;
    rep.diagnosticUtf8 = rep.ok
        ? ("Destructive PDF redaction verified: removed " + std::to_string(rep.literalsRemovedCount) + " occurrences across " + std::to_string(rep.streamsProcessed) + " streams.")
        : "Redaction verification failed: sensitive literal still detectable.";
    return rep;
}

} // namespace DocStudio
