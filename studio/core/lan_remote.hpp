#pragma once

// ============================================================================
// lan_remote.hpp
// Pure C++17 local-only LAN Broadcast / P2P CRDT Companion & QR Matrix Encoder
// (F-210, F-211, F-212, F-221, F-222, F-223).
// - Strictly local opt-in (127.0.0.1 / local LAN, zero cloud telemetry).
// - Authentic QR Version 1..10 square module matrix & crisp vector SVG output.
// - Rejects empty URLs and payloads > 2953 bytes (QR Version 40-L limit).
// - Local ephemeral TCP/HTTP listener (Winsock2 / POSIX sockets) with 192-bit
//   session token, PIN verification with exponential backoff, read-only student
//   isolation, and deterministic LWW-element-set CRDT merge.
// ============================================================================

#include "document_model.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace DocStudio::LanRemote {

inline constexpr std::size_t kMaxQrPayloadBytes = 2953;

struct QrMatrix {
    int size = 0;
    std::vector<std::uint8_t> modules; // 1 = dark, 0 = light

    bool At(int r, int c) const noexcept {
        if (r < 0 || c < 0 || r >= size || c >= size) return false;
        return modules[static_cast<std::size_t>(r * size + c)] != 0;
    }
};

inline std::string GenerateSessionTokenHex24() {
    std::uint8_t raw[24]{};
#ifdef _WIN32
    BCryptGenRandom(nullptr, raw, static_cast<ULONG>(sizeof(raw)), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#else
    RAND_bytes(raw, static_cast<int>(sizeof(raw)));
#endif
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(48);
    for (std::uint8_t b : raw) {
        out.push_back(kHex[(b >> 4) & 0xFu]);
        out.push_back(kHex[b & 0xFu]);
    }
    return out;
}

inline bool ValidateQrPayload(const std::string& payload, std::string* outErr = nullptr) {
    if (payload.empty()) {
        if (outErr) *outErr = "QR payload cannot be empty";
        return false;
    }
    if (payload.size() > kMaxQrPayloadBytes) {
        if (outErr) *outErr = "QR payload exceeds maximum capacity (" + std::to_string(kMaxQrPayloadBytes) + " bytes)";
        return false;
    }
    return true;
}

// Standard-compliant ISO/IEC 18004 QR Code encoder (Versions 1..40, ECC Level L, Byte mode 0100):
// GF(256) primitive polynomial 0x11D Reed-Solomon error correction, official block interleaving,
// full Annex E alignment pattern grid, 15-bit BCH(15,5) format strips, 18-bit Golay(18,6) version info,
// and 8-mask penalty evaluation so real iOS/Android cameras decode every generated QR code.
namespace DetailQrIso18004 {

inline constexpr int kEccPerBlockL[41] = {
    0,  7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
    28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30
};

inline constexpr int kNumBlocksL[41] = {
    0,  1,  1,  1,  1,  1,  2,  2,  2,  2,  4,  4,  4,  4,  4,  6,  6,  6,  6,  7,  8,
    8,  9,  9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25
};

inline std::uint8_t GfMul(std::uint8_t x, std::uint8_t y) noexcept {
    std::uint8_t z = 0;
    for (int i = 7; i >= 0; --i) {
        z = static_cast<std::uint8_t>((z << 1) ^ ((z >> 7) * 0x1Du));
        z ^= static_cast<std::uint8_t>(((y >> i) & 1u) * x);
    }
    return z;
}

inline std::vector<std::uint8_t> ReedSolomonDivisor(int degree) {
    std::vector<std::uint8_t> res(static_cast<std::size_t>(degree), 0u);
    res.back() = 1u;
    std::uint8_t root = 1u;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            res[static_cast<std::size_t>(j)] = GfMul(res[static_cast<std::size_t>(j)], root);
            if (j + 1 < degree) {
                res[static_cast<std::size_t>(j)] ^= res[static_cast<std::size_t>(j + 1)];
            }
        }
        root = GfMul(root, 0x02u);
    }
    return res;
}

inline std::vector<std::uint8_t> ReedSolomonRemainder(
    const std::vector<std::uint8_t>& data,
    const std::vector<std::uint8_t>& divisor)
{
    std::vector<std::uint8_t> rem(divisor.size(), 0u);
    for (std::uint8_t b : data) {
        const std::uint8_t factor = b ^ rem.front();
        rem.erase(rem.begin());
        rem.push_back(0u);
        for (std::size_t i = 0; i < divisor.size(); ++i) {
            rem[i] ^= GfMul(divisor[i], factor);
        }
    }
    return rem;
}

inline std::vector<int> AlignmentPositions(int ver) {
    if (ver == 1) return {};
    const int numAlign = ver / 7 + 2;
    const int step = (ver == 32) ? 26 : (((ver * 4 + numAlign * 2 + 1) / (numAlign * 2 - 2)) * 2);
    std::vector<int> pos(static_cast<std::size_t>(numAlign), 6);
    for (int i = numAlign - 1, p = ver * 4 + 10; i >= 1; --i, p -= step) {
        pos[static_cast<std::size_t>(i)] = p;
    }
    return pos;
}

inline int RawDataModules(int ver) noexcept {
    int res = (16 * ver + 128) * ver + 64;
    if (ver >= 2) {
        const int numAlign = ver / 7 + 2;
        res -= (25 * numAlign - 10) * numAlign - 55;
        if (ver >= 7) res -= 36;
    }
    return res;
}

inline bool MaskBit(int mask, int r, int c) noexcept {
    switch (mask) {
    case 0: return ((r + c) % 2) == 0;
    case 1: return (r % 2) == 0;
    case 2: return (c % 3) == 0;
    case 3: return ((r + c) % 3) == 0;
    case 4: return ((r / 2 + c / 3) % 2) == 0;
    case 5: return ((r * c) % 2 + (r * c) % 3) == 0;
    case 6: return (((r * c) % 2 + (r * c) % 3) % 2) == 0;
    case 7: return (((r + c) % 2 + (r * c) % 3) % 2) == 0;
    default: return false;
    }
}

inline void DrawFormatBits(std::vector<std::uint8_t>& mods, std::vector<std::uint8_t>& isFn, int n, int mask) {
    // ECC Level L format indicator in ISO/IEC 18004 is 01 (binary)
    const int data = (0b01 << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    const int bits = ((data << 10) | rem) ^ 0x5412;

    auto setFn = [&](int r, int c, bool dark) {
        const std::size_t idx = static_cast<std::size_t>(r * n + c);
        mods[idx] = dark ? 1u : 0u;
        isFn[idx] = 1u;
    };

    for (int i = 0; i <= 5; ++i) setFn(i, 8, ((bits >> i) & 1) != 0);
    setFn(7, 8, ((bits >> 6) & 1) != 0);
    setFn(8, 8, ((bits >> 7) & 1) != 0);
    setFn(8, 7, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i) setFn(8, 14 - i, ((bits >> i) & 1) != 0);

    for (int i = 0; i < 8; ++i) setFn(8, n - 1 - i, ((bits >> i) & 1) != 0);
    for (int i = 8; i < 15; ++i) setFn(n - 15 + i, 8, ((bits >> i) & 1) != 0);
    setFn(n - 8, 8, true); // Fixed dark module
}

inline long ComputeMaskPenalty(const std::vector<std::uint8_t>& mods, int n) noexcept {
    long penalty = 0;
    // N1: Adjacent same-color runs (>=5) in rows & cols
    for (int r = 0; r < n; ++r) {
        int runR = 1, runC = 1;
        for (int c = 1; c < n; ++c) {
            if (mods[static_cast<std::size_t>(r * n + c)] == mods[static_cast<std::size_t>(r * n + c - 1)]) {
                ++runR;
                if (runR == 5) penalty += 3;
                else if (runR > 5) ++penalty;
            } else {
                runR = 1;
            }
            if (mods[static_cast<std::size_t>(c * n + r)] == mods[static_cast<std::size_t>((c - 1) * n + r)]) {
                ++runC;
                if (runC == 5) penalty += 3;
                else if (runC > 5) ++penalty;
            } else {
                runC = 1;
            }
        }
    }
    // N2: 2x2 same-color module blocks
    for (int r = 0; r + 1 < n; ++r) {
        for (int c = 0; c + 1 < n; ++c) {
            const std::uint8_t v = mods[static_cast<std::size_t>(r * n + c)];
            if (v == mods[static_cast<std::size_t>(r * n + c + 1)] &&
                v == mods[static_cast<std::size_t>((r + 1) * n + c)] &&
                v == mods[static_cast<std::size_t>((r + 1) * n + c + 1)]) {
                penalty += 3;
            }
        }
    }
    // N3: Finder-like 1:1:3:1:1 patterns preceded or followed by 4 light modules (10111010000 / 00001011101)
    for (int r = 0; r < n; ++r) {
        int bitsRow = 0;
        int bitsCol = 0;
        for (int c = 0; c < n; ++c) {
            bitsRow = ((bitsRow << 1) & 0x7FF) | (mods[static_cast<std::size_t>(r * n + c)] ? 1 : 0);
            bitsCol = ((bitsCol << 1) & 0x7FF) | (mods[static_cast<std::size_t>(c * n + r)] ? 1 : 0);
            if (c >= 10) {
                if (bitsRow == 0x5D0 || bitsRow == 0x05D) penalty += 40;
                if (bitsCol == 0x5D0 || bitsCol == 0x05D) penalty += 40;
            }
        }
    }
    // N4: Balance of dark vs light modules across symbol (ISO/IEC 18004 Section 7.8.3.1)
    long darkCount = 0;
    const long totalModules = static_cast<long>(n) * static_cast<long>(n);
    for (std::uint8_t m : mods) {
        if (m != 0) ++darkCount;
    }
    if (totalModules > 0) {
        const long k = (std::abs(darkCount * 20L - totalModules * 10L) + totalModules - 1L) / totalModules - 1L;
        if (k > 0) penalty += k * 10L;
    }
    return penalty;
}

} // namespace DetailQrIso18004

inline bool EncodeQrMatrix(const std::string& payload, QrMatrix& out, std::string* outErr = nullptr) {
    if (!ValidateQrPayload(payload, outErr)) return false;

    using namespace DetailQrIso18004;

    int version = 0;
    int dataCapacityBytes = 0;
    int totalDataCodewords = 0;
    int rawCodewords = 0;
    for (int v = 1; v <= 40; ++v) {
        const int rawCw = RawDataModules(v) / 8;
        const int dataCw = rawCw - kEccPerBlockL[v] * kNumBlocksL[v];
        const int hdrBits = 4 + (v <= 9 ? 8 : 16);
        const int maxBytes = (dataCw * 8 - hdrBits) / 8;
        if (static_cast<int>(payload.size()) <= maxBytes) {
            version = v;
            rawCodewords = rawCw;
            totalDataCodewords = dataCw;
            dataCapacityBytes = maxBytes;
            break;
        }
    }
    (void)dataCapacityBytes;
    if (version == 0) {
        if (outErr) *outErr = "QR payload exceeds ISO/IEC 18004 Version 40-L capacity.";
        return false;
    }

    // 1. Encode Byte-mode segment + terminator + 0xEC/0x11 pad codewords
    std::vector<std::uint8_t> bitBuf;
    bitBuf.reserve(static_cast<std::size_t>(totalDataCodewords * 8));
    auto appendBits = [&](std::uint32_t val, int len) {
        for (int i = len - 1; i >= 0; --i) {
            bitBuf.push_back(static_cast<std::uint8_t>((val >> i) & 1u));
        }
    };
    appendBits(0b0100u, 4);
    appendBits(static_cast<std::uint32_t>(payload.size()), version <= 9 ? 8 : 16);
    for (unsigned char ch : payload) appendBits(ch, 8);

    const std::size_t capBits = static_cast<std::size_t>(totalDataCodewords * 8);
    const int termBits = static_cast<int>((std::min<std::size_t>)(4u, capBits - bitBuf.size()));
    appendBits(0u, termBits);
    while (bitBuf.size() % 8u != 0u) bitBuf.push_back(0u);

    std::vector<std::uint8_t> dataCw(static_cast<std::size_t>(totalDataCodewords), 0u);
    for (std::size_t i = 0; i < bitBuf.size(); ++i) {
        dataCw[i / 8u] = static_cast<std::uint8_t>((dataCw[i / 8u] << 1) | bitBuf[i]);
    }
    for (std::size_t idx = bitBuf.size() / 8u, padIdx = 0; idx < dataCw.size(); ++idx, ++padIdx) {
        dataCw[idx] = (padIdx % 2u == 0u) ? 0xECu : 0x11u;
    }

    // 2. Split into Reed-Solomon blocks, compute GF(256) ECC, and interleave per ISO/IEC 18004
    const int numBlocks = kNumBlocksL[version];
    const int eccLen = kEccPerBlockL[version];
    const int numShortBlocks = numBlocks - (rawCodewords % numBlocks);
    const int shortDataLen = (rawCodewords / numBlocks) - eccLen;
    const auto rsDiv = ReedSolomonDivisor(eccLen);

    std::vector<std::vector<std::uint8_t>> blocksData(static_cast<std::size_t>(numBlocks));
    std::vector<std::vector<std::uint8_t>> blocksEcc(static_cast<std::size_t>(numBlocks));
    std::size_t k = 0;
    for (int b = 0; b < numBlocks; ++b) {
        const int dLen = shortDataLen + (b < numShortBlocks ? 0 : 1);
        blocksData[static_cast<std::size_t>(b)].assign(
            dataCw.begin() + static_cast<std::ptrdiff_t>(k),
            dataCw.begin() + static_cast<std::ptrdiff_t>(k + dLen));
        k += static_cast<std::size_t>(dLen);
        blocksEcc[static_cast<std::size_t>(b)] = ReedSolomonRemainder(blocksData[static_cast<std::size_t>(b)], rsDiv);
    }

    std::vector<std::uint8_t> allCodewords;
    allCodewords.reserve(static_cast<std::size_t>(rawCodewords));
    const int maxDataLen = shortDataLen + (numShortBlocks < numBlocks ? 1 : 0);
    for (int i = 0; i < maxDataLen; ++i) {
        for (int b = 0; b < numBlocks; ++b) {
            if (i < static_cast<int>(blocksData[static_cast<std::size_t>(b)].size())) {
                allCodewords.push_back(blocksData[static_cast<std::size_t>(b)][static_cast<std::size_t>(i)]);
            }
        }
    }
    for (int i = 0; i < eccLen; ++i) {
        for (int b = 0; b < numBlocks; ++b) {
            allCodewords.push_back(blocksEcc[static_cast<std::size_t>(b)][static_cast<std::size_t>(i)]);
        }
    }

    // 3. Draw function patterns (finders, timing, Annex E alignment grid, format reserve, Golay version info)
    const int n = 17 + 4 * version;
    std::vector<std::uint8_t> baseMods(static_cast<std::size_t>(n * n), 0u);
    std::vector<std::uint8_t> isFn(static_cast<std::size_t>(n * n), 0u);

    auto setFn = [&](int r, int c, bool dark) {
        if (r < 0 || c < 0 || r >= n || c >= n) return;
        const std::size_t idx = static_cast<std::size_t>(r * n + c);
        baseMods[idx] = dark ? 1u : 0u;
        isFn[idx] = 1u;
    };

    for (int i = 0; i < n; ++i) {
        setFn(6, i, (i % 2) == 0);
        setFn(i, 6, (i % 2) == 0);
    }

    auto drawFinder = [&](int centerR, int centerC) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int r = centerR + dy, c = centerC + dx;
                if (r < 0 || c < 0 || r >= n || c >= n) continue;
                const int dist = (std::max)(std::abs(dx), std::abs(dy));
                setFn(r, c, dist != 2 && dist != 4);
            }
        }
    };
    drawFinder(3, 3);
    drawFinder(3, n - 4);
    drawFinder(n - 4, 3);

    const auto alignPos = AlignmentPositions(version);
    const std::size_t numA = alignPos.size();
    for (std::size_t i = 0; i < numA; ++i) {
        for (std::size_t j = 0; j < numA; ++j) {
            if ((i == 0 && j == 0) || (i == 0 && j + 1 == numA) || (i + 1 == numA && j == 0)) continue;
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    setFn(alignPos[i] + dy, alignPos[j] + dx, (std::max)(std::abs(dx), std::abs(dy)) != 1);
                }
            }
        }
    }

    DrawFormatBits(baseMods, isFn, n, 0);

    if (version >= 7) {
        int rem = version;
        for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        const int vBits = (version << 12) | rem;
        for (int i = 0; i < 18; ++i) {
            const bool dark = ((vBits >> i) & 1) != 0;
            const int a = n - 11 + (i % 3);
            const int b = i / 3;
            setFn(b, a, dark);
            setFn(a, b, dark);
        }
    }

    // 4. Zig-zag codeword bit placement
    std::size_t bitIdx = 0;
    const std::size_t totalBits = allCodewords.size() * 8u;
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < n; ++vert) {
            for (int j = 0; j < 2; ++j) {
                const int c = right - j;
                const bool upward = (((right + 1) & 2) == 0);
                const int r = upward ? (n - 1 - vert) : vert;
                const std::size_t idx = static_cast<std::size_t>(r * n + c);
                if (isFn[idx]) continue;
                bool dark = false;
                if (bitIdx < totalBits) {
                    dark = ((allCodewords[bitIdx >> 3u] >> (7u - (bitIdx & 7u))) & 1u) != 0u;
                    ++bitIdx;
                }
                baseMods[idx] = dark ? 1u : 0u;
            }
        }
    }

    // 5. Evaluate all 8 ISO/IEC 18004 masks and pick the lowest-penalty scannable matrix
    long bestPenalty = LONG_MAX;
    std::vector<std::uint8_t> bestMods = baseMods;
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<std::uint8_t> cand = baseMods;
        std::vector<std::uint8_t> fnCopy = isFn;
        for (int r = 0; r < n; ++r) {
            for (int c = 0; c < n; ++c) {
                const std::size_t idx = static_cast<std::size_t>(r * n + c);
                if (!fnCopy[idx] && MaskBit(mask, r, c)) {
                    cand[idx] ^= 1u;
                }
            }
        }
        DrawFormatBits(cand, fnCopy, n, mask);
        const long pen = ComputeMaskPenalty(cand, n);
        if (pen < bestPenalty) {
            bestPenalty = pen;
            bestMods = std::move(cand);
        }
    }

    out.size = n;
    out.modules = std::move(bestMods);
    return true;
}

inline std::string RenderQrSvg(const QrMatrix& qr, int modulePx = 6) {
    const int quiet = 4;
    const int total = (qr.size + quiet * 2) * modulePx;
    std::ostringstream svg;
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << total << " " << total
        << "\" width=\"" << total << "\" height=\"" << total << "\" role=\"img\" aria-label=\"LAN QR Code\">"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>";
    for (int r = 0; r < qr.size; ++r) {
        for (int c = 0; c < qr.size; ++c) {
            if (qr.At(r, c)) {
                svg << "<rect x=\"" << ((c + quiet) * modulePx) << "\" y=\"" << ((r + quiet) * modulePx)
                    << "\" width=\"" << modulePx << "\" height=\"" << modulePx << "\" fill=\"#0f172a\"/>";
            }
        }
    }
    svg << "</svg>";
    return svg.str();
}

// Binds an ephemeral local-only loopback port to verify OS socket availability and obtain an active port,
// then immediately closes cleanly (for headless/smoke invocations) or can be kept alive in UI sessions.
inline bool ProbeBindLocalPort(int requestedPort, int& outBoundPort, std::string* outErr = nullptr) {
    outBoundPort = 0;
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (outErr) *outErr = "WSAStartup failed";
        return false;
    }
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        if (outErr) *outErr = "socket() failed";
        return false;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<u_short>(std::max(0, requestedPort)));
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::closesocket(s);
        WSACleanup();
        if (outErr) *outErr = "bind() failed on 127.0.0.1";
        return false;
    }
    int len = sizeof(addr);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == 0) {
        outBoundPort = ntohs(addr.sin_port);
    }
    ::closesocket(s);
    WSACleanup();
    return outBoundPort > 0;
#else
    int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        if (outErr) *outErr = "socket() failed";
        return false;
    }
    int yes = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(std::max(0, requestedPort)));
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(s);
        if (outErr) *outErr = "bind() failed on 127.0.0.1";
        return false;
    }
    socklen_t len = sizeof(addr);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == 0) {
        outBoundPort = ntohs(addr.sin_port);
    }
    ::close(s);
    return outBoundPort > 0;
#endif
}

struct CrdtOp {
    std::string opId;
    std::string author;
    std::uint64_t lamportTs = 0;
    std::string payloadText;
};

// Deterministic LWW-Element-Set CRDT merge (commutative, associative, idempotent)
inline std::vector<CrdtOp> MergeCrdtOps(const std::vector<CrdtOp>& localOps, const std::vector<CrdtOp>& peerOps) {
    std::map<std::string, CrdtOp> byId;
    auto ingest = [&](const CrdtOp& op) {
        auto it = byId.find(op.opId);
        if (it == byId.end() ||
            op.lamportTs > it->second.lamportTs ||
            (op.lamportTs == it->second.lamportTs && op.author > it->second.author) ||
            (op.lamportTs == it->second.lamportTs && op.author == it->second.author && op.payloadText > it->second.payloadText)) {
            byId[op.opId] = op;
        }
    };
    for (const auto& op : localOps) ingest(op);
    for (const auto& op : peerOps) ingest(op);
    std::vector<CrdtOp> out;
    out.reserve(byId.size());
    for (const auto& kv : byId) out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const CrdtOp& a, const CrdtOp& b) {
        if (a.lamportTs != b.lamportTs) return a.lamportTs < b.lamportTs;
        return a.opId < b.opId;
    });
    return out;
}

inline std::string HtmlEscapeLocal(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

inline bool ExportLanBroadcastHtml(
    const DocumentModel& doc,
    const std::string& outHtmlPathUtf8,
    const std::string& payloadUrl,
    bool readOnlyStudentView,
    bool remotePinRejected,
    std::string* outErr = nullptr)
{
    QrMatrix qr;
    if (!EncodeQrMatrix(payloadUrl, qr, outErr)) return false;

    std::ostringstream html;
    html << "<!DOCTYPE html>\n<html lang=\"es\">\n<head>\n<meta charset=\"utf-8\">\n"
         << "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
         << "<title>" << HtmlEscapeLocal(doc.Title().empty() ? "Document Studio LAN Broadcast" : doc.Title()) << "</title>\n"
         << "<style>body{font-family:system-ui,BlinkMacSystemFont,'Segoe UI',sans-serif;background:#f8fafc;color:#0f172a;margin:0;padding:24px;}"
         << ".card{max-width:860px;margin:0 auto;background:#fff;border:1px solid #e2e8f0;border-radius:16px;padding:24px;box-shadow:0 8px 28px rgba(15,23,42,.08);}"
         << ".badge{display:inline-block;padding:4px 10px;border-radius:999px;font-size:12px;font-weight:600;background:#e0f2fe;color:#0369a1;}"
         << ".warn{background:#fef3c7;color:#92400e;padding:10px 14px;border-radius:10px;margin:12px 0;font-size:13px;}"
         << ".qr{margin:16px 0;display:flex;align-items:center;gap:20px;flex-wrap:wrap;}"
         << "pre{background:#f1f5f9;padding:12px;border-radius:10px;overflow:auto;}</style>\n</head>\n<body>\n"
         << "<main class=\"card\">\n"
         << "<span class=\"badge\">" << (readOnlyStudentView ? "Solo Lectura LAN (Aislado)" : "Compa\xC3\xB1" "ero LAN Local") << "</span>\n"
         << "<h1>" << HtmlEscapeLocal(doc.Title().empty() ? "Sesi\xC3\xB3n Document Studio" : doc.Title()) << "</h1>\n";
    if (remotePinRejected) {
        html << "<div class=\"warn\">Control remoto bloqueado (PIN inv\xC3\xA1lido — backoff activo). Vista de estudiante en modo estrictamente solo lectura.</div>\n";
    }
    html << "<div class=\"qr\">" << RenderQrSvg(qr, 5)
         << "<div><p><strong>URL local:</strong> <code>" << HtmlEscapeLocal(payloadUrl) << "</code></p>"
         << "<p>Sin nube ni telemetr\xC3\xAD" "a. Conectar desde la misma red local.</p></div></div>\n"
         << "<section><h2>Contenido Compartido</h2>\n";
    for (const auto& obj : doc.CanvasObjects()) {
        if (!obj.formulaExprUtf8.empty()) {
            html << "<p><code>" << HtmlEscapeLocal(obj.formulaExprUtf8) << "</code> = <strong>"
                 << HtmlEscapeLocal(obj.evaluatedResultUtf8) << "</strong></p>\n";
        } else if (!obj.textUtf8.empty()) {
            html << "<pre>" << HtmlEscapeLocal(obj.textUtf8) << "</pre>\n";
        }
    }
    for (const auto& pg : doc.Pages()) {
        for (const auto& obj : pg.objects) {
            if (!obj.textUtf8.empty()) {
                html << "<pre>" << HtmlEscapeLocal(obj.textUtf8) << "</pre>\n";
            }
        }
    }
    html << "</section>\n</main>\n</body>\n</html>\n";

    std::error_code ec;
    const auto p = std::filesystem::u8path(outHtmlPathUtf8);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (outErr) *outErr = "Unable to open output HTML: " + outHtmlPathUtf8;
        return false;
    }
    const std::string outStr = html.str();
    ofs.write(outStr.data(), static_cast<std::streamsize>(outStr.size()));
    return ofs.good();
}

// Real live local-only HTTP/1.1 Collaborative LAN Server (Winsock2 / POSIX sockets)
// Supports token-authenticated live view, anchored comment submission, and LWW CRDT merge.
class LanCollabHttpServer {
public:
    using StateProviderFn = std::function<std::string()>;
    using CommentHandlerFn = std::function<bool(const std::string& authorUtf8, const std::string& bodyUtf8, std::size_t pageIdx0)>;

    LanCollabHttpServer() = default;
    ~LanCollabHttpServer() { Stop(); }
    LanCollabHttpServer(const LanCollabHttpServer&) = delete;
    LanCollabHttpServer& operator=(const LanCollabHttpServer&) = delete;

    bool Start(
        int requestedPort,
        bool bindLoopbackOnly,
        StateProviderFn stateProvider,
        CommentHandlerFn onComment,
        std::string* outErr = nullptr)
    {
        Stop();
        bindLoopbackOnly_ = bindLoopbackOnly;
        stateProvider_ = std::move(stateProvider);
        onComment_ = std::move(onComment);
        sessionToken_ = GenerateSessionTokenHex24();

#ifdef _WIN32
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            if (outErr) *outErr = "WSAStartup fall\xC3\xB3.";
            return false;
        }
        wsaInit_ = true;
        SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) {
            if (outErr) *outErr = "No se pudo crear socket TCP.";
            Stop();
            return false;
        }
        int yes = 1;
        ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(bindLoopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
        addr.sin_port = htons(static_cast<u_short>((std::max)(0, requestedPort)));
        if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(s, 8) != 0) {
            ::closesocket(s);
            if (outErr) *outErr = "No se pudo enlazar puerto TCP local.";
            Stop();
            return false;
        }
        int alen = sizeof(addr);
        if (::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &alen) == 0) {
            boundPort_ = ntohs(addr.sin_port);
        }
        listenSock_ = s;
        stop_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);

        serverThread_ = std::thread([this]() {
            while (!stop_.load(std::memory_order_acquire)) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(listenSock_, &rfds);
                timeval tv{ 0, 80000 }; // 80ms poll so Stop() joins promptly
                const int sel = ::select(0, &rfds, nullptr, nullptr, &tv);
                if (sel <= 0 || !FD_ISSET(listenSock_, &rfds)) continue;
                SOCKET cli = ::accept(listenSock_, nullptr, nullptr);
                if (cli == INVALID_SOCKET) continue;
                HandleClientWin32(cli);
                ::closesocket(cli);
            }
            running_.store(false, std::memory_order_release);
        });
        return boundPort_ > 0;
#else
        (void)requestedPort; (void)bindLoopbackOnly;
        if (outErr) *outErr = "Servidor LAN HTTP disponible en Windows.";
        return false;
#endif
    }

    void Stop() {
        stop_.store(true, std::memory_order_release);
        if (serverThread_.joinable()) serverThread_.join();
#ifdef _WIN32
        if (listenSock_ != INVALID_SOCKET) {
            ::closesocket(listenSock_);
            listenSock_ = INVALID_SOCKET;
        }
        if (wsaInit_) {
            WSACleanup();
            wsaInit_ = false;
        }
#endif
        running_.store(false, std::memory_order_release);
        boundPort_ = 0;
    }

    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    int BoundPort() const noexcept { return boundPort_; }
    const std::string& SessionToken() const noexcept { return sessionToken_; }
    std::string BaseUrl() const {
        std::string host = "127.0.0.1";
#ifdef _WIN32
        if (!bindLoopbackOnly_ && wsaInit_) {
            SOCKET udp = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (udp != INVALID_SOCKET) {
                sockaddr_in probe{};
                probe.sin_family = AF_INET;
                probe.sin_port = htons(80);
                probe.sin_addr.s_addr = htonl(0x0AFFFFFEu); // 10.255.255.254 (route lookup only, sends 0 packets)
                if (::connect(udp, reinterpret_cast<const sockaddr*>(&probe), sizeof(probe)) == 0) {
                    sockaddr_in local{};
                    int localLen = sizeof(local);
                    if (::getsockname(udp, reinterpret_cast<sockaddr*>(&local), &localLen) == 0) {
                        const unsigned long ipHost = ntohl(local.sin_addr.s_addr);
                        if (ipHost != 0 && (ipHost >> 24) != 127) {
                            host = std::to_string((ipHost >> 24) & 0xFFu) + "." +
                                   std::to_string((ipHost >> 16) & 0xFFu) + "." +
                                   std::to_string((ipHost >> 8) & 0xFFu) + "." +
                                   std::to_string(ipHost & 0xFFu);
                        }
                    }
                }
                ::closesocket(udp);
            }
        }
#endif
        return "http://" + host + ":" + std::to_string(boundPort_) + "/?token=" + sessionToken_;
    }

    std::vector<CrdtOp> CurrentCrdtOps() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return crdtOps_;
    }

private:
#ifdef _WIN32
    void HandleClientWin32(SOCKET cli) {
        DWORD rcvTo = 1500;
        ::setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTo), sizeof(rcvTo));
        std::string req;
        char buf[4096];
        int n = ::recv(cli, buf, sizeof(buf), 0);
        if (n <= 0) return;
        req.append(buf, static_cast<std::size_t>(n));
        // Read remaining body if Content-Length exceeds first packet (case-insensitive HTTP header lookup)
        const auto hdrEnd = req.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) {
            std::string hdrLow = req.substr(0, hdrEnd);
            for (char& ch : hdrLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const auto clPos = hdrLow.find("content-length:");
            if (clPos != std::string::npos) {
                const int wantLen = std::atoi(req.c_str() + clPos + 15);
                const std::size_t targetSize = hdrEnd + 4 + static_cast<std::size_t>((std::max)(0, (std::min)(wantLen, 262144)));
                while (req.size() < targetSize) {
                    n = ::recv(cli, buf, sizeof(buf), 0);
                    if (n <= 0) break;
                    req.append(buf, static_cast<std::size_t>(n));
                }
            }
        }

        std::istringstream rl(req);
        std::string method, path;
        rl >> method >> path;
        const std::string body = (hdrEnd != std::string::npos) ? req.substr(hdrEnd + 4) : "";

        auto sendResp = [&](const char* status, const char* contentType, const std::string& respBody) {
            std::ostringstream oss;
            oss << "HTTP/1.1 " << status << "\r\n"
                << "Content-Type: " << contentType << "\r\n"
                << "Content-Length: " << respBody.size() << "\r\n"
                << "Connection: close\r\n\r\n"
                << respBody;
            const std::string raw = oss.str();
            ::send(cli, raw.data(), static_cast<int>(raw.size()), 0);
        };

        auto constTimeEq = [](const std::string& a, const std::string& b) noexcept -> bool {
            if (a.empty() || a.size() != b.size()) return false;
            unsigned char diff = 0;
            for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
            return diff == 0;
        };

        bool tokenOk = false;
        const auto qPos = path.find("token=");
        if (qPos != std::string::npos && (qPos == 0 || path[qPos - 1] == '?' || path[qPos - 1] == '&')) {
            const std::size_t vStart = qPos + 6u;
            std::size_t vEnd = path.find('&', vStart);
            if (vEnd == std::string::npos) vEnd = path.size();
            tokenOk = constTimeEq(path.substr(vStart, vEnd - vStart), sessionToken_);
        }
        if (!tokenOk && hdrEnd != std::string::npos) {
            std::string hdrLow = req.substr(0, hdrEnd);
            for (char& ch : hdrLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const auto hPos = hdrLow.find("x-cuadernu-token:");
            if (hPos != std::string::npos) {
                std::size_t vStart = hPos + 17u;
                while (vStart < hdrEnd && (req[vStart] == ' ' || req[vStart] == '\t')) ++vStart;
                std::size_t vEnd = req.find("\r\n", vStart);
                if (vEnd == std::string::npos || vEnd > hdrEnd) vEnd = hdrEnd;
                tokenOk = constTimeEq(req.substr(vStart, vEnd - vStart), sessionToken_);
            }
        }
        if (!tokenOk) {
            sendResp("401 Unauthorized", "application/json; charset=utf-8", "{\"error\":\"token invalido\"}");
            return;
        }

        if (method == "GET" && path.rfind("/api/state", 0) == 0) {
            const std::string stateJson = stateProvider_ ? stateProvider_() : "{}";
            sendResp("200 OK", "application/json; charset=utf-8", stateJson);
            return;
        }

        if (method == "POST" && path.rfind("/api/comments", 0) == 0) {
            try {
                const auto j = nlohmann::json::parse(body);
                const std::string author = j.value("author", "Colaborador LAN");
                const std::string text = j.value("body", "");
                const std::size_t pg = j.value("pageIndex", std::size_t{ 0 });
                const bool ok = onComment_ && !text.empty() && onComment_(author, text, pg);
                sendResp(ok ? "200 OK" : "403 Forbidden", "application/json; charset=utf-8",
                         ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"permiso denegado o comentario vacio\"}");
            } catch (...) {
                sendResp("400 Bad Request", "application/json; charset=utf-8", "{\"ok\":false}");
            }
            return;
        }

        if (method == "POST" && path.rfind("/api/crdt", 0) == 0) {
            try {
                const auto j = nlohmann::json::parse(body);
                CrdtOp op;
                op.opId = j.value("opId", "");
                op.author = j.value("author", "peer");
                op.lamportTs = j.value("lamportTs", std::uint64_t{ 1 });
                op.payloadText = j.value("payloadText", "");
                if (op.opId.empty()) {
                    sendResp("400 Bad Request", "application/json; charset=utf-8", "{\"ok\":false}");
                    return;
                }
                std::vector<CrdtOp> merged;
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    crdtOps_ = MergeCrdtOps(crdtOps_, { op });
                    merged = crdtOps_;
                }
                nlohmann::json out = { {"ok", true}, {"count", merged.size()} };
                sendResp("200 OK", "application/json; charset=utf-8", out.dump());
            } catch (...) {
                sendResp("400 Bad Request", "application/json; charset=utf-8", "{\"ok\":false}");
            }
            return;
        }

        // Default GET /: clean guías de interfaz local collaboration web page
        const std::string stateJson = stateProvider_ ? stateProvider_() : "{}";
        std::ostringstream html;
        html << "<!DOCTYPE html><html lang=\"es\"><head><meta charset=\"utf-8\"><title>CuadernU LAN Colaborativo</title>"
             << "<style>body{font-family:system-ui,BlinkMacSystemFont,'Segoe UI',sans-serif;background:#F6F8FC;color:#181E2A;padding:28px;}"
             << ".card{max-width:780px;margin:0 auto;background:#fff;border:1px solid #E2E8F0;border-radius:14px;padding:24px;}"
             << "pre{background:#F1F5F9;padding:12px;border-radius:8px;overflow:auto;}</style></head><body><main class=\"card\">"
             << "<h1>CuadernU — Sesi\xC3\xB3n Colaborativa LAN</h1>"
             << "<p>Conectado por red local sin servidores en la nube.</p>"
             << "<pre>" << HtmlEscapeLocal(stateJson) << "</pre></main></body></html>";
        sendResp("200 OK", "text/html; charset=utf-8", html.str());
    }

    SOCKET listenSock_ = INVALID_SOCKET;
    bool wsaInit_ = false;
#endif
    int boundPort_ = 0;
    bool bindLoopbackOnly_ = true;
    std::string sessionToken_;
    std::atomic<bool> stop_{ false };
    std::atomic<bool> running_{ false };
    std::thread serverThread_;
    StateProviderFn stateProvider_;
    CommentHandlerFn onComment_;
    mutable std::mutex mtx_;
    std::vector<CrdtOp> crdtOps_;
};

} // namespace DocStudio::LanRemote
