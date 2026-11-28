#pragma once

#include "../core/doc_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio {

// ============================================================================
// Destructive PDF Redaction Engine (Phase 3.4)
// Truly removes sensitive text from PDF content streams (not a cosmetic overlay)
// and paints solid black redaction boxes over the redacted areas.
// ============================================================================

struct PdfRedactionRequest {
    std::vector<std::string> sensitiveLiteralsUtf8;
    std::vector<DocRect> blackOutBoxesPt; // Optional visual black boxes painted on page 0
    bool stripMetadataInfo = true;
};

struct PdfRedactionReport {
    bool ok = false;
    std::size_t streamsProcessed = 0;
    std::size_t literalsRemovedCount = 0;
    bool verifiedZeroLeakInRawBytes = false;
    bool verifiedZeroLeakInExtractedText = false;
    std::string diagnosticUtf8;
};

class PdfRedactor {
public:
    // Destructively removes every target literal from decompressed and uncompressed PDF content
    // streams (plus PDF Info dictionary if stripMetadataInfo is true), paints solid black boxes,
    // rebuilds valid PDF structure, and verifies 0 leaked occurrences in both raw bytes & text!
    static PdfRedactionReport RedactPdfBytesDestructively(
        const std::vector<std::uint8_t>& srcPdfBytes,
        const PdfRedactionRequest& req,
        std::vector<std::uint8_t>& outRedactedPdfBytes);
};

} // namespace DocStudio
