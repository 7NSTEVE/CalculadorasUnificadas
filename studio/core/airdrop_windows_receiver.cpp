#include "airdrop_windows_receiver.hpp"
#include "cudoc_v2/cudoc_v2.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#endif

namespace DocStudio::AirDropWin {

namespace {

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsImageFilename(const std::string& fname) {
    const std::string low = ToLowerAscii(fname);
    return low.ends_with(".jpg") || low.ends_with(".jpeg") || low.ends_with(".png") ||
           low.ends_with(".bmp") || low.ends_with(".webp") || low.ends_with(".gif") ||
           low.ends_with(".heic") || low.ends_with(".tif") || low.ends_with(".tiff");
}

bool IsSafeRelativePath(const std::string& p) {
    if (p.empty() || p.size() > 512u) return false;
    if (p.find('\0') != std::string::npos) return false;
    if (p.front() == '/' || p.front() == '\\') return false;
    if (p.size() >= 2u && p[1] == ':') return false;
    std::string cur;
    for (std::size_t i = 0; i <= p.size(); ++i) {
        if (i == p.size() || p[i] == '/' || p[i] == '\\') {
            if (cur == "..") return false;
            cur.clear();
        } else {
            cur.push_back(p[i]);
        }
    }
    return true;
}

std::string StripLeadingDotSlash(std::string p) {
    while (p.rfind("./", 0) == 0 || p.rfind(".\\", 0) == 0) {
        p.erase(0, 2);
    }
    return p;
}

std::string BaseFilename(const std::string& relPath) {
    const auto slash = relPath.find_last_of("/\\");
    return (slash == std::string::npos) ? relPath : relPath.substr(slash + 1u);
}

void WriteBeU16(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void WriteBeU32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void WriteBeU64(std::vector<std::uint8_t>& buf, std::uint64_t v) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buf.push_back(static_cast<std::uint8_t>((v >> shift) & 0xFFu));
    }
}

std::uint64_t ReadBeUint(const std::uint8_t* p, std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i) {
        v = (v << 8) | static_cast<std::uint64_t>(p[i]);
    }
    return v;
}

// ============================================================================
// Binary Property List (bplist00) internal encoder/decoder
// ============================================================================

void AppendIntObject(std::vector<std::uint8_t>& out, std::uint64_t val) {
    if (val <= 0xFFu) {
        out.push_back(0x10u);
        out.push_back(static_cast<std::uint8_t>(val));
    } else if (val <= 0xFFFFu) {
        out.push_back(0x11u);
        WriteBeU16(out, static_cast<std::uint16_t>(val));
    } else if (val <= 0xFFFFFFFFu) {
        out.push_back(0x12u);
        WriteBeU32(out, static_cast<std::uint32_t>(val));
    } else {
        out.push_back(0x13u);
        WriteBeU64(out, val);
    }
}

void AppendSizedHeader(std::vector<std::uint8_t>& out, std::uint8_t highNibble, std::size_t count) {
    if (count < 15u) {
        out.push_back(static_cast<std::uint8_t>(highNibble | static_cast<std::uint8_t>(count)));
    } else {
        out.push_back(static_cast<std::uint8_t>(highNibble | 0x0Fu));
        AppendIntObject(out, static_cast<std::uint64_t>(count));
    }
}

void FlattenBplistNodes(const BplistNode& node, std::vector<const BplistNode*>& table, std::vector<std::size_t>& indicesOut) {
    const std::size_t myIdx = table.size();
    table.push_back(&node);
    indicesOut.push_back(myIdx);
    if (const auto* arr = std::get_if<BplistArray>(&node.value)) {
        for (const auto& ch : *arr) {
            FlattenBplistNodes(ch, table, indicesOut);
        }
    } else if (const auto* dict = std::get_if<BplistDict>(&node.value)) {
        for (const auto& kv : *dict) {
            FlattenBplistNodes(kv.second, table, indicesOut);
        }
    }
}

struct BplistEncoderState {
    std::vector<BplistNode> pool;

    std::size_t AddNode(const BplistNode& n) {
        const std::size_t idx = pool.size();
        pool.push_back(n);
        return idx;
    }
};

std::size_t CollectBplistGraph(const BplistNode& node, std::vector<BplistNode>& flat, std::vector<std::vector<std::size_t>>& childRefs) {
    const std::size_t myIdx = flat.size();
    flat.push_back(node);
    childRefs.emplace_back();

    if (const auto* arr = std::get_if<BplistArray>(&node.value)) {
        std::vector<std::size_t> refs;
        refs.reserve(arr->size());
        for (const auto& item : *arr) {
            refs.push_back(CollectBplistGraph(item, flat, childRefs));
        }
        childRefs[myIdx] = std::move(refs);
    } else if (const auto* dict = std::get_if<BplistDict>(&node.value)) {
        std::vector<std::size_t> refs;
        refs.reserve(dict->size() * 2u);
        for (const auto& [k, v] : *dict) {
            BplistNode keyNode{ k };
            refs.push_back(CollectBplistGraph(keyNode, flat, childRefs));
        }
        for (const auto& [k, v] : *dict) {
            refs.push_back(CollectBplistGraph(v, flat, childRefs));
        }
        childRefs[myIdx] = std::move(refs);
    }
    return myIdx;
}

bool DecodeBplistObjectAt(
    std::span<const std::uint8_t> data,
    const std::vector<std::uint64_t>& offsets,
    std::uint8_t refSize,
    std::uint64_t objIdx,
    int depth,
    BplistNode& outNode,
    std::string* outErr)
{
    if (depth > 32) {
        if (outErr) *outErr = "bplist00 profundidad maxima excedida.";
        return false;
    }
    if (objIdx >= offsets.size()) {
        if (outErr) *outErr = "bplist00 indice fuera de rango.";
        return false;
    }
    const std::uint64_t off = offsets[static_cast<std::size_t>(objIdx)];
    if (off >= data.size()) {
        if (outErr) *outErr = "bplist00 offset fuera de rango.";
        return false;
    }

    const std::uint8_t marker = data[static_cast<std::size_t>(off)];
    const std::uint8_t hi = marker & 0xF0u;
    const std::uint8_t lo = marker & 0x0Fu;

    auto readLength = [&](std::size_t& pos, std::uint64_t& lenOut) -> bool {
        if (lo < 0x0Fu) {
            lenOut = lo;
            pos = static_cast<std::size_t>(off + 1u);
            return true;
        }
        if (off + 2u > data.size()) return false;
        const std::uint8_t intMarker = data[static_cast<std::size_t>(off + 1u)];
        if ((intMarker & 0xF0u) != 0x10u) return false;
        const std::size_t nBytes = static_cast<std::size_t>(1u) << (intMarker & 0x0Fu);
        if (nBytes > 8u || off + 2u + nBytes > data.size()) return false;
        lenOut = ReadBeUint(&data[static_cast<std::size_t>(off + 2u)], nBytes);
        pos = static_cast<std::size_t>(off + 2u + nBytes);
        return true;
    };

    if (marker == 0x08u) { outNode.value = false; return true; }
    if (marker == 0x09u) { outNode.value = true; return true; }
    if (marker == 0x00u) { outNode.value = false; return true; }

    if (hi == 0x10u) {
        const std::size_t nBytes = static_cast<std::size_t>(1u) << lo;
        if (nBytes > 8u || off + 1u + nBytes > data.size()) return false;
        outNode.value = static_cast<std::int64_t>(ReadBeUint(&data[static_cast<std::size_t>(off + 1u)], nBytes));
        return true;
    }
    if (hi == 0x40u) {
        std::size_t pos = 0;
        std::uint64_t len = 0;
        if (!readLength(pos, len) || pos > data.size() || len > data.size() - pos) return false;
        outNode.value = std::vector<std::uint8_t>(data.begin() + static_cast<std::ptrdiff_t>(pos),
            data.begin() + static_cast<std::ptrdiff_t>(pos + len));
        return true;
    }
    if (hi == 0x50u) {
        std::size_t pos = 0;
        std::uint64_t len = 0;
        if (!readLength(pos, len) || pos > data.size() || len > data.size() - pos) return false;
        outNode.value = std::string(reinterpret_cast<const char*>(&data[pos]), static_cast<std::size_t>(len));
        return true;
    }
    if (hi == 0x60u) {
        // UTF-16BE string -> UTF-8
        std::size_t pos = 0;
        std::uint64_t charCount = 0;
        if (!readLength(pos, charCount) || pos > data.size() || charCount > (data.size() - pos) / 2u) return false;
        std::string utf8;
        utf8.reserve(static_cast<std::size_t>(charCount));
        for (std::uint64_t i = 0; i < charCount; ++i) {
            const std::uint16_t ch = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(data[pos + i * 2u]) << 8) | data[pos + i * 2u + 1u]);
            if (ch < 0x80u) {
                utf8.push_back(static_cast<char>(ch));
            } else if (ch < 0x800u) {
                utf8.push_back(static_cast<char>(0xC0u | (ch >> 6)));
                utf8.push_back(static_cast<char>(0x80u | (ch & 0x3Fu)));
            } else {
                utf8.push_back(static_cast<char>(0xE0u | (ch >> 12)));
                utf8.push_back(static_cast<char>(0x80u | ((ch >> 6) & 0x3Fu)));
                utf8.push_back(static_cast<char>(0x80u | (ch & 0x3Fu)));
            }
        }
        outNode.value = std::move(utf8);
        return true;
    }
    if (hi == 0xA0u) {
        std::size_t pos = 0;
        std::uint64_t count = 0;
        if (!readLength(pos, count) || count > 4096u || pos > data.size() || count * refSize > data.size() - pos) return false;
        BplistArray arr;
        arr.reserve(static_cast<std::size_t>(count));
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::uint64_t ref = ReadBeUint(&data[pos + i * refSize], refSize);
            BplistNode item{};
            if (!DecodeBplistObjectAt(data, offsets, refSize, ref, depth + 1, item, outErr)) return false;
            arr.push_back(std::move(item));
        }
        outNode.value = std::move(arr);
        return true;
    }
    if (hi == 0xD0u) {
        std::size_t pos = 0;
        std::uint64_t count = 0;
        if (!readLength(pos, count) || count > 4096u || pos > data.size() || count * 2u * refSize > data.size() - pos) return false;
        BplistDict dict;
        dict.reserve(static_cast<std::size_t>(count));
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::uint64_t kRef = ReadBeUint(&data[pos + i * refSize], refSize);
            const std::uint64_t vRef = ReadBeUint(&data[pos + (count + i) * refSize], refSize);
            BplistNode kNode{}, vNode{};
            if (!DecodeBplistObjectAt(data, offsets, refSize, kRef, depth + 1, kNode, outErr)) return false;
            if (!DecodeBplistObjectAt(data, offsets, refSize, vRef, depth + 1, vNode, outErr)) return false;
            const auto* ks = std::get_if<std::string>(&kNode.value);
            if (!ks) return false;
            dict.emplace_back(*ks, std::move(vNode));
        }
        outNode.value = std::move(dict);
        return true;
    }
    if (outErr) *outErr = "bplist00 marcador no soportado.";
    return false;
}

const BplistNode* FindDictKey(const BplistDict& d, std::string_view key) {
    for (const auto& [k, v] : d) {
        if (k == key) return &v;
    }
    return nullptr;
}

} // namespace

// ============================================================================
// 1. BLE AirDrop Discovery Beacon & Radio Probes
// ============================================================================

std::uint16_t ComputeContactHash16(std::string_view normalizedContactUtf8) {
    if (normalizedContactUtf8.empty()) return 0;
    const std::string hex = CudocV2Storage::ComputeSha256Hex(
        reinterpret_cast<const std::uint8_t*>(normalizedContactUtf8.data()),
        normalizedContactUtf8.size());
    if (hex.size() < 4u) return 0;
    return static_cast<std::uint16_t>(std::strtoul(hex.substr(0, 4).c_str(), nullptr, 16));
}

std::vector<std::uint8_t> EncodeBleAirDropBeacon(const BleAirDropBeacon& beacon, bool includeCompanyId) {
    std::vector<std::uint8_t> out;
    out.reserve(includeCompanyId ? BleAirDropBeacon::kTotalLengthWithCid : 20u);
    if (includeCompanyId) {
        out.push_back(static_cast<std::uint8_t>(BleAirDropBeacon::kVendorCompanyId & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((BleAirDropBeacon::kVendorCompanyId >> 8) & 0xFFu));
    }
    out.push_back(BleAirDropBeacon::kTypeAirDrop);
    out.push_back(BleAirDropBeacon::kBodyLength);
    for (int i = 0; i < 8; ++i) out.push_back(0x00u);
    out.push_back(beacon.version);
    WriteBeU16(out, beacon.accountHash);
    WriteBeU16(out, beacon.phoneHash);
    WriteBeU16(out, beacon.emailHash);
    WriteBeU16(out, beacon.email2Hash);
    out.push_back(0x00u);
    return out;
}

bool DecodeBleAirDropBeacon(std::span<const std::uint8_t> data, BleAirDropBeacon& outBeacon, std::string* outErr) {
    if (data.size() < 20u) {
        if (outErr) *outErr = "Paquete BLE demasiado corto.";
        return false;
    }
    std::size_t off = 0;
    if (data.size() >= 22u && data[0] != BleAirDropBeacon::kTypeAirDrop) {
        const std::uint16_t cid = static_cast<std::uint16_t>(data[0]) |
                                  static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8);
        if (cid != BleAirDropBeacon::kVendorCompanyId) {
            if (outErr) *outErr = "Company ID BLE invalido (se esperaba 0x004C).";
            return false;
        }
        off = 2u;
    }
    if (data.size() - off < 20u || data[off] != BleAirDropBeacon::kTypeAirDrop || data[off + 1u] != BleAirDropBeacon::kBodyLength) {
        if (outErr) *outErr = "Subtipo o longitud BLE no corresponde a AirDrop (0x05, 0x12).";
        return false;
    }
    const auto body = data.subspan(off + 2u, BleAirDropBeacon::kBodyLength);
    outBeacon.version = body[8];
    outBeacon.accountHash = static_cast<std::uint16_t>((static_cast<std::uint16_t>(body[9]) << 8) | body[10]);
    outBeacon.phoneHash   = static_cast<std::uint16_t>((static_cast<std::uint16_t>(body[11]) << 8) | body[12]);
    outBeacon.emailHash   = static_cast<std::uint16_t>((static_cast<std::uint16_t>(body[13]) << 8) | body[14]);
    outBeacon.email2Hash  = static_cast<std::uint16_t>((static_cast<std::uint16_t>(body[15]) << 8) | body[16]);
    return true;
}

BluetoothRadioProbe ProbeWindowsBluetoothRadio() {
    BluetoothRadioProbe probe{};
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(L"BluetoothAPIs.dll");
    if (!mod) {
        probe.detailUtf8 = "BluetoothAPIs.dll no disponible.";
        return probe;
    }
    probe.apiAvailable = true;
    struct FindRadioParams { DWORD dwSize; };
    using FindFirstFn = HANDLE(WINAPI*)(const FindRadioParams*, HANDLE*);
    using FindCloseFn = BOOL(WINAPI*)(HANDLE);
    auto findFirst = reinterpret_cast<FindFirstFn>(GetProcAddress(mod, "BluetoothFindFirstRadio"));
    auto findClose = reinterpret_cast<FindCloseFn>(GetProcAddress(mod, "BluetoothFindRadioClose"));
    if (findFirst && findClose) {
        FindRadioParams params{ sizeof(FindRadioParams) };
        HANDLE hRadio = nullptr;
        HANDLE hFind = findFirst(&params, &hRadio);
        if (hFind) {
            probe.radioPresent = true;
            probe.detailUtf8 = "Radio Bluetooth activa detectada en Windows.";
            if (hRadio) CloseHandle(hRadio);
            findClose(hFind);
        } else {
            probe.radioPresent = false;
            probe.detailUtf8 = "No hay radio Bluetooth encendida o conectada.";
        }
    }
    FreeLibrary(mod);
#else
    probe.detailUtf8 = "Plataforma no Windows.";
#endif
    return probe;
}

AwdlHardwareProbe ProbeAwdlHardwareStatus() {
    AwdlHardwareProbe out{};
    const auto bt = ProbeWindowsBluetoothRadio();
    out.bluetoothRadioPresent = bt.radioPresent;
    out.mdnsResponderReady = true;
    out.httpProtocolReady = true;
    // Standard Windows NDIS Wi-Fi miniport drivers (e.g., Intel Netwtw14.sys) do not expose raw 802.11 AWDL
    // action frame injection without a dedicated AWDL adapter/driver. Report honestly and offer Wi-Fi LAN + AirDrop HTTP fallback.
    out.rawAwdlInterfaceAvailable = false;
    out.diagnosticUtf8 = bt.radioPresent
        ? "Experimental: protocolo HTTP/bplist00/cpio disponible solo en red local (radio Bluetooth detectada). Windows no dispone de interfaz AWDL 802.11 ni certificados TLS de fabricante para recepcion directa AirDrop; utiliza el buzon Wi-Fi LAN autenticado de CuadernU."
        : "Experimental: protocolo HTTP/bplist00/cpio disponible solo en red local (sin radio Bluetooth ni interfaz AWDL 802.11 en Windows). Para transferir fotos o documentos desde otro dispositivo utiliza el buzon Wi-Fi LAN autenticado de CuadernU.";
    return out;
}

// ============================================================================
// 2. mDNS / DNS-SD Service Record
// ============================================================================

std::map<std::string, std::string> BuildMdnsTxtRecord(const AirDropMdnsRecord& rec) {
    return { { "flags", std::to_string(rec.flags) } };
}

bool ParseMdnsTxtRecord(
    const std::map<std::string, std::string>& txt,
    const std::string& instanceNodeId,
    std::uint16_t port,
    AirDropMdnsRecord& outRec)
{
    auto it = txt.find("flags");
    if (it == txt.end() || it->second.empty()) return false;
    char* endPtr = nullptr;
    const unsigned long v = std::strtoul(it->second.c_str(), &endPtr, 10);
    if (!endPtr || *endPtr != '\0') return false;
    outRec.nodeIdHex = instanceNodeId;
    outRec.port = port;
    outRec.flags = static_cast<std::uint32_t>(v);
    return true;
}

std::vector<std::uint8_t> BuildMdnsAnnouncePacket(const AirDropMdnsRecord& rec, const std::string& hostNameLocal) {
    // RFC 6762 mDNS response frame publishing PTR + SRV + TXT for _airdrop._tcp.local.
    std::vector<std::uint8_t> pkt;
    pkt.reserve(256);
    WriteBeU16(pkt, 0x0000u); // Transaction ID = 0 for mDNS
    WriteBeU16(pkt, 0x8400u); // Standard authoritative response
    WriteBeU16(pkt, 0u);      // QDCOUNT
    WriteBeU16(pkt, 3u);      // ANCOUNT (PTR, SRV, TXT)
    WriteBeU16(pkt, 0u);      // NSCOUNT
    WriteBeU16(pkt, 0u);      // ARCOUNT

    auto writeDnsName = [&](const std::string& fqdn) {
        std::size_t start = 0;
        while (start < fqdn.size()) {
            std::size_t dot = fqdn.find('.', start);
            if (dot == std::string::npos) dot = fqdn.size();
            const std::size_t len = dot - start;
            if (len > 0 && len < 64u) {
                pkt.push_back(static_cast<std::uint8_t>(len));
                pkt.insert(pkt.end(), fqdn.begin() + static_cast<std::ptrdiff_t>(start),
                    fqdn.begin() + static_cast<std::ptrdiff_t>(dot));
            }
            start = dot + 1u;
        }
        pkt.push_back(0x00u);
    };

    const std::string serviceFqdn = "_airdrop._tcp.local";
    const std::string instanceFqdn = rec.nodeIdHex + "." + serviceFqdn;
    const std::string hostFqdn = hostNameLocal.empty() ? "cuadernu.local" : hostNameLocal;

    // 1. PTR record
    writeDnsName(serviceFqdn);
    WriteBeU16(pkt, 12u);     // TYPE PTR
    WriteBeU16(pkt, 0x0001u); // CLASS IN
    WriteBeU32(pkt, 120u);    // TTL
    std::vector<std::uint8_t> ptrRdata;
    {
        std::size_t st = 0;
        while (st < instanceFqdn.size()) {
            std::size_t dot = instanceFqdn.find('.', st);
            if (dot == std::string::npos) dot = instanceFqdn.size();
            const std::size_t len = dot - st;
            if (len > 0 && len < 64u) {
                ptrRdata.push_back(static_cast<std::uint8_t>(len));
                ptrRdata.insert(ptrRdata.end(), instanceFqdn.begin() + static_cast<std::ptrdiff_t>(st),
                    instanceFqdn.begin() + static_cast<std::ptrdiff_t>(dot));
            }
            st = dot + 1u;
        }
        ptrRdata.push_back(0u);
    }
    WriteBeU16(pkt, static_cast<std::uint16_t>(ptrRdata.size()));
    pkt.insert(pkt.end(), ptrRdata.begin(), ptrRdata.end());

    // 2. SRV record
    writeDnsName(instanceFqdn);
    WriteBeU16(pkt, 33u);     // TYPE SRV
    WriteBeU16(pkt, 0x8001u); // CLASS IN + cache flush
    WriteBeU32(pkt, 120u);
    std::vector<std::uint8_t> srvRdata;
    WriteBeU16(srvRdata, 0u);
    WriteBeU16(srvRdata, 0u);
    WriteBeU16(srvRdata, rec.port);
    {
        std::size_t st = 0;
        while (st < hostFqdn.size()) {
            std::size_t dot = hostFqdn.find('.', st);
            if (dot == std::string::npos) dot = hostFqdn.size();
            const std::size_t len = dot - st;
            if (len > 0 && len < 64u) {
                srvRdata.push_back(static_cast<std::uint8_t>(len));
                srvRdata.insert(srvRdata.end(), hostFqdn.begin() + static_cast<std::ptrdiff_t>(st),
                    hostFqdn.begin() + static_cast<std::ptrdiff_t>(dot));
            }
            st = dot + 1u;
        }
        srvRdata.push_back(0u);
    }
    WriteBeU16(pkt, static_cast<std::uint16_t>(srvRdata.size()));
    pkt.insert(pkt.end(), srvRdata.begin(), srvRdata.end());

    // 3. TXT record ("flags=1019")
    writeDnsName(instanceFqdn);
    WriteBeU16(pkt, 16u);     // TYPE TXT
    WriteBeU16(pkt, 0x8001u);
    WriteBeU32(pkt, 120u);
    const std::string kv = "flags=" + std::to_string(rec.flags);
    WriteBeU16(pkt, static_cast<std::uint16_t>(kv.size() + 1u));
    pkt.push_back(static_cast<std::uint8_t>(kv.size()));
    pkt.insert(pkt.end(), kv.begin(), kv.end());
    return pkt;
}

// ============================================================================
// 3. Binary Property List (bplist00) & POSIX cpio + gzip Codec
// ============================================================================

std::vector<std::uint8_t> EncodeBplist00(const BplistNode& root) {
    std::vector<BplistNode> flat;
    std::vector<std::vector<std::size_t>> childRefs;
    CollectBplistGraph(root, flat, childRefs);

    const std::uint8_t refSize = (flat.size() <= 255u) ? 1u : 2u;
    std::vector<std::uint8_t> out = { 'b', 'p', 'l', 'i', 's', 't', '0', '0' };
    std::vector<std::uint64_t> offsets(flat.size(), 0u);

    auto writeRef = [&](std::size_t idx) {
        if (refSize == 1u) out.push_back(static_cast<std::uint8_t>(idx));
        else WriteBeU16(out, static_cast<std::uint16_t>(idx));
    };

    for (std::size_t i = 0; i < flat.size(); ++i) {
        offsets[i] = out.size();
        const auto& v = flat[i].value;
        if (const auto* b = std::get_if<bool>(&v)) {
            out.push_back(*b ? 0x09u : 0x08u);
        } else if (const auto* iv = std::get_if<std::int64_t>(&v)) {
            AppendIntObject(out, static_cast<std::uint64_t>(*iv));
        } else if (const auto* sv = std::get_if<std::string>(&v)) {
            AppendSizedHeader(out, 0x50u, sv->size());
            out.insert(out.end(), sv->begin(), sv->end());
        } else if (const auto* bv = std::get_if<std::vector<std::uint8_t>>(&v)) {
            AppendSizedHeader(out, 0x40u, bv->size());
            out.insert(out.end(), bv->begin(), bv->end());
        } else if (const auto* av = std::get_if<BplistArray>(&v)) {
            AppendSizedHeader(out, 0xA0u, av->size());
            for (std::size_t ref : childRefs[i]) writeRef(ref);
        } else if (const auto* dv = std::get_if<BplistDict>(&v)) {
            AppendSizedHeader(out, 0xD0u, dv->size());
            for (std::size_t ref : childRefs[i]) writeRef(ref);
        }
    }

    const std::uint64_t offsetTableStart = out.size();
    const std::uint8_t offsetSize = (offsetTableStart <= 0xFFFFu) ? 2u : 4u;
    for (std::uint64_t off : offsets) {
        if (offsetSize == 2u) WriteBeU16(out, static_cast<std::uint16_t>(off));
        else WriteBeU32(out, static_cast<std::uint32_t>(off));
    }

    // 32-byte bplist00 trailer
    for (int i = 0; i < 6; ++i) out.push_back(0u);
    out.push_back(offsetSize);
    out.push_back(refSize);
    WriteBeU64(out, static_cast<std::uint64_t>(flat.size()));
    WriteBeU64(out, 0u); // topObject = 0
    WriteBeU64(out, offsetTableStart);
    return out;
}

bool DecodeBplist00(std::span<const std::uint8_t> bytes, BplistNode& outRoot, std::string* outErr) {
    if (bytes.size() < 40u || std::memcmp(bytes.data(), "bplist00", 8) != 0) {
        if (outErr) *outErr = "Cabecera bplist00 invalida.";
        return false;
    }
    const std::size_t trOff = bytes.size() - 32u;
    const std::uint8_t offsetSize = bytes[trOff + 6u];
    const std::uint8_t refSize = bytes[trOff + 7u];
    const std::uint64_t numObjects = ReadBeUint(&bytes[trOff + 8u], 8u);
    const std::uint64_t topObject = ReadBeUint(&bytes[trOff + 16u], 8u);
    const std::uint64_t offsetTableStart = ReadBeUint(&bytes[trOff + 24u], 8u);

    if ((offsetSize != 1u && offsetSize != 2u && offsetSize != 4u && offsetSize != 8u) ||
        (refSize != 1u && refSize != 2u && refSize != 4u) ||
        numObjects == 0 || numObjects > 16384u ||
        offsetTableStart < 8u || offsetTableStart + numObjects * offsetSize > trOff) {
        if (outErr) *outErr = "Trailer bplist00 corrupto.";
        return false;
    }

    std::vector<std::uint64_t> offsets(static_cast<std::size_t>(numObjects), 0u);
    for (std::uint64_t i = 0; i < numObjects; ++i) {
        offsets[static_cast<std::size_t>(i)] = ReadBeUint(&bytes[static_cast<std::size_t>(offsetTableStart + i * offsetSize)], offsetSize);
    }
    return DecodeBplistObjectAt(bytes, offsets, refSize, topObject, 0, outRoot, outErr);
}

std::vector<std::uint8_t> EncodeDiscoverRequestBplist(const DiscoverRequest& req) {
    BplistDict d;
    if (!req.senderRecordData.empty()) d.emplace_back("SenderRecordData", BplistNode{ req.senderRecordData });
    return EncodeBplist00(BplistNode{ std::move(d) });
}

bool DecodeDiscoverRequestBplist(std::span<const std::uint8_t> data, DiscoverRequest& outReq, std::string* outErr) {
    BplistNode root{};
    if (!DecodeBplist00(data, root, outErr)) return false;
    const auto* d = std::get_if<BplistDict>(&root.value);
    if (!d) return false;
    outReq = {};
    if (const auto* rec = FindDictKey(*d, "SenderRecordData")) {
        if (const auto* b = std::get_if<std::vector<std::uint8_t>>(&rec->value)) outReq.senderRecordData = *b;
    }
    return true;
}

std::vector<std::uint8_t> EncodeDiscoverResponseBplist(const DiscoverResponse& resp) {
    BplistDict d;
    d.emplace_back("ReceiverComputerName", BplistNode{ resp.receiverComputerName });
    d.emplace_back("ReceiverModelName", BplistNode{ resp.receiverModelName });
    if (!resp.receiverMediaCapabilities.empty()) {
        d.emplace_back("ReceiverMediaCapabilities", BplistNode{ resp.receiverMediaCapabilities });
    }
    return EncodeBplist00(BplistNode{ std::move(d) });
}

bool DecodeDiscoverResponseBplist(std::span<const std::uint8_t> data, DiscoverResponse& outResp, std::string* outErr) {
    BplistNode root{};
    if (!DecodeBplist00(data, root, outErr)) return false;
    const auto* d = std::get_if<BplistDict>(&root.value);
    if (!d) return false;
    outResp = {};
    if (const auto* n = FindDictKey(*d, "ReceiverComputerName")) {
        if (const auto* s = std::get_if<std::string>(&n->value)) outResp.receiverComputerName = *s;
    }
    if (const auto* m = FindDictKey(*d, "ReceiverModelName")) {
        if (const auto* s = std::get_if<std::string>(&m->value)) outResp.receiverModelName = *s;
    }
    if (const auto* c = FindDictKey(*d, "ReceiverMediaCapabilities")) {
        if (const auto* b = std::get_if<std::vector<std::uint8_t>>(&c->value)) outResp.receiverMediaCapabilities = *b;
    }
    return !outResp.receiverComputerName.empty();
}

std::vector<std::uint8_t> EncodeAskRequestBplist(const AskRequest& req) {
    BplistDict d;
    d.emplace_back("SenderID", BplistNode{ req.senderId });
    d.emplace_back("SenderComputerName", BplistNode{ req.senderComputerName });
    d.emplace_back("SenderModelName", BplistNode{ req.senderModelName });
    BplistArray filesArr;
    for (const auto& f : req.files) {
        BplistDict fd;
        fd.emplace_back("FileName", BplistNode{ f.fileNameUtf8 });
        fd.emplace_back("FileBomPath", BplistNode{ f.bomPathUtf8.empty() ? ("./" + f.fileNameUtf8) : f.bomPathUtf8 });
        fd.emplace_back("FileType", BplistNode{ f.utiTypeUtf8 });
        fd.emplace_back("FileIsDirectory", BplistNode{ f.isDirectory });
        fd.emplace_back("FileSize", BplistNode{ static_cast<std::int64_t>(f.sizeBytes) });
        filesArr.push_back(BplistNode{ std::move(fd) });
    }
    d.emplace_back("Files", BplistNode{ std::move(filesArr) });
    return EncodeBplist00(BplistNode{ std::move(d) });
}

bool DecodeAskRequestBplist(std::span<const std::uint8_t> data, AskRequest& outReq, std::string* outErr) {
    BplistNode root{};
    if (!DecodeBplist00(data, root, outErr)) return false;
    const auto* d = std::get_if<BplistDict>(&root.value);
    if (!d) return false;
    outReq = {};
    if (const auto* v = FindDictKey(*d, "SenderID")) if (auto* s = std::get_if<std::string>(&v->value)) outReq.senderId = *s;
    if (const auto* v = FindDictKey(*d, "SenderComputerName")) if (auto* s = std::get_if<std::string>(&v->value)) outReq.senderComputerName = *s;
    if (const auto* v = FindDictKey(*d, "SenderModelName")) if (auto* s = std::get_if<std::string>(&v->value)) outReq.senderModelName = *s;
    if (const auto* v = FindDictKey(*d, "Files")) {
        if (const auto* arr = std::get_if<BplistArray>(&v->value)) {
            for (const auto& fn : *arr) {
                const auto* fd = std::get_if<BplistDict>(&fn.value);
                if (!fd) continue;
                AirDropFileMeta fm{};
                if (const auto* x = FindDictKey(*fd, "FileName")) if (auto* s = std::get_if<std::string>(&x->value)) fm.fileNameUtf8 = *s;
                if (const auto* x = FindDictKey(*fd, "FileBomPath")) if (auto* s = std::get_if<std::string>(&x->value)) fm.bomPathUtf8 = *s;
                if (const auto* x = FindDictKey(*fd, "FileType")) if (auto* s = std::get_if<std::string>(&x->value)) fm.utiTypeUtf8 = *s;
                if (const auto* x = FindDictKey(*fd, "FileIsDirectory")) if (auto* b = std::get_if<bool>(&x->value)) fm.isDirectory = *b;
                if (const auto* x = FindDictKey(*fd, "FileSize")) if (auto* n = std::get_if<std::int64_t>(&x->value)) fm.sizeBytes = static_cast<std::uint64_t>((std::max<std::int64_t>)(0, *n));
                outReq.files.push_back(std::move(fm));
            }
        }
    }
    return true;
}

std::vector<std::uint8_t> EncodeAskResponseBplist(const AskResponse& resp) {
    BplistDict d;
    d.emplace_back("ReceiverComputerName", BplistNode{ resp.receiverComputerName });
    d.emplace_back("ReceiverModelName", BplistNode{ resp.receiverModelName });
    d.emplace_back("Accepted", BplistNode{ resp.accepted });
    if (!resp.rejectReasonUtf8.empty()) d.emplace_back("Reason", BplistNode{ resp.rejectReasonUtf8 });
    return EncodeBplist00(BplistNode{ std::move(d) });
}

bool DecodeAskResponseBplist(std::span<const std::uint8_t> data, AskResponse& outResp, std::string* outErr) {
    BplistNode root{};
    if (!DecodeBplist00(data, root, outErr)) return false;
    const auto* d = std::get_if<BplistDict>(&root.value);
    if (!d) return false;
    outResp = {};
    if (const auto* v = FindDictKey(*d, "ReceiverComputerName")) if (auto* s = std::get_if<std::string>(&v->value)) outResp.receiverComputerName = *s;
    if (const auto* v = FindDictKey(*d, "ReceiverModelName")) if (auto* s = std::get_if<std::string>(&v->value)) outResp.receiverModelName = *s;
    if (const auto* v = FindDictKey(*d, "Accepted")) if (auto* b = std::get_if<bool>(&v->value)) outResp.accepted = *b;
    if (const auto* v = FindDictKey(*d, "Reason")) if (auto* s = std::get_if<std::string>(&v->value)) outResp.rejectReasonUtf8 = *s;
    return true;
}

bool PackCpioGzip(std::span<const CpioEntry> entries, std::vector<std::uint8_t>& outGzip, std::string* outErr) {
    std::vector<std::uint8_t> cpio;
    auto appendOdcHeader = [&](const std::string& name, std::uint32_t mode, std::size_t fileSize, std::uint32_t ino) {
        char hdr[77]{};
        const std::size_t nameSize = name.size() + 1u;
        std::snprintf(hdr, sizeof(hdr),
            "070707%06o%06o%06o%06o%06o%06o%06o%011o%06o%011llo",
            0u, ino & 0777777u, mode & 0777777u, 0u, 0u, 1u, 0u, 0u,
            static_cast<unsigned>(nameSize & 0777777u),
            static_cast<unsigned long long>(fileSize));
        cpio.insert(cpio.end(), hdr, hdr + 76);
        cpio.insert(cpio.end(), name.begin(), name.end());
        cpio.push_back('\0');
    };

    std::uint32_t ino = 1u;
    for (const auto& e : entries) {
        const std::string clean = StripLeadingDotSlash(e.relativePath);
        if (!IsSafeRelativePath(clean)) {
            if (outErr) *outErr = "Ruta insegura en archivo cpio: " + e.relativePath;
            return false;
        }
        appendOdcHeader("./" + clean, e.mode, e.content.size(), ino++);
        cpio.insert(cpio.end(), e.content.begin(), e.content.end());
    }
    appendOdcHeader("TRAILER!!!", 0u, 0u, 0u);

    z_stream zs{};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        if (outErr) *outErr = "deflateInit2 (gzip) fallo.";
        return false;
    }
    outGzip.clear();
    outGzip.resize(deflateBound(&zs, static_cast<uLong>(cpio.size())) + 32u);
    zs.next_in = cpio.data();
    zs.avail_in = static_cast<uInt>(cpio.size());
    zs.next_out = outGzip.data();
    zs.avail_out = static_cast<uInt>(outGzip.size());
    const int rc = deflate(&zs, Z_FINISH);
    const std::size_t finalSize = static_cast<std::size_t>(zs.total_out);
    deflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        if (outErr) *outErr = "deflate gzip incompleto.";
        return false;
    }
    outGzip.resize(finalSize);
    return true;
}

bool UnpackCpioGzip(
    std::span<const std::uint8_t> gzipBytes,
    std::vector<CpioEntry>& outEntries,
    std::size_t maxTotalBytes,
    std::string* outErr)
{
    outEntries.clear();
    if (gzipBytes.size() < 10u || gzipBytes[0] != 0x1Fu || gzipBytes[1] != 0x8Bu) {
        if (outErr) *outErr = "Cabecera gzip invalida.";
        return false;
    }

    z_stream zs{};
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        if (outErr) *outErr = "inflateInit2 fallo.";
        return false;
    }
    zs.next_in = const_cast<Bytef*>(gzipBytes.data());
    zs.avail_in = static_cast<uInt>(gzipBytes.size());

    std::vector<std::uint8_t> cpio;
    std::uint8_t chunk[16384];
    int rc = Z_OK;
    while (rc == Z_OK) {
        zs.next_out = chunk;
        zs.avail_out = static_cast<uInt>(sizeof(chunk));
        rc = inflate(&zs, Z_NO_FLUSH);
        const std::size_t produced = sizeof(chunk) - zs.avail_out;
        if (cpio.size() + produced > maxTotalBytes) {
            inflateEnd(&zs);
            if (outErr) *outErr = "Limite maximo de descompresion cpio/gzip excedido.";
            return false;
        }
        cpio.insert(cpio.end(), chunk, chunk + produced);
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK) {
            inflateEnd(&zs);
            if (outErr) *outErr = "Flujo gzip corrupto.";
            return false;
        }
    }
    inflateEnd(&zs);

    auto parseOctal = [](const std::uint8_t* p, std::size_t n, std::uint64_t& valOut) -> bool {
        valOut = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (p[i] < '0' || p[i] > '7') return false;
            valOut = (valOut << 3) | static_cast<std::uint64_t>(p[i] - '0');
        }
        return true;
    };

    std::size_t pos = 0;
    while (pos + 76u <= cpio.size()) {
        if (std::memcmp(&cpio[pos], "070707", 6) != 0) {
            if (outErr) *outErr = "Cabecera cpio odc 070707 invalida.";
            return false;
        }
        std::uint64_t mode = 0, nameSize = 0, fileSize = 0;
        if (!parseOctal(&cpio[pos + 18u], 6u, mode) ||
            !parseOctal(&cpio[pos + 59u], 6u, nameSize) ||
            !parseOctal(&cpio[pos + 65u], 11u, fileSize)) {
            if (outErr) *outErr = "Campos octales cpio corruptos.";
            return false;
        }
        pos += 76u;
        if (nameSize == 0 || pos + nameSize > cpio.size()) {
            if (outErr) *outErr = "Nombre cpio truncado.";
            return false;
        }
        std::string rawName(reinterpret_cast<const char*>(&cpio[pos]), static_cast<std::size_t>(nameSize - 1u));
        pos += static_cast<std::size_t>(nameSize);
        if (rawName == "TRAILER!!!") return true;

        if (pos + fileSize > cpio.size()) {
            if (outErr) *outErr = "Contenido cpio truncado.";
            return false;
        }
        const std::string clean = StripLeadingDotSlash(rawName);
        if (!clean.empty() && clean != ".") {
            if (!IsSafeRelativePath(clean)) {
                if (outErr) *outErr = "Bloqueado path traversal en archivo AirDrop: " + rawName;
                return false;
            }
            if ((mode & 0170000u) != 0040000u) { // Skip directories, keep files
                CpioEntry entry{};
                entry.relativePath = clean;
                entry.mode = static_cast<std::uint32_t>(mode);
                entry.content.assign(cpio.begin() + static_cast<std::ptrdiff_t>(pos),
                    cpio.begin() + static_cast<std::ptrdiff_t>(pos + fileSize));
                outEntries.push_back(std::move(entry));
            }
        }
        pos += static_cast<std::size_t>(fileSize);
    }
    if (outErr) *outErr = "Archivo cpio sin marcador TRAILER!!!.";
    return false;
}

// ============================================================================
// 4. Native Windows AirDrop HTTP/bplist00/gzip+cpio Server & Client
// ============================================================================

AirDropWindowsServer::AirDropWindowsServer(std::string computerName, std::string modelName)
    : computerName_(std::move(computerName)), modelName_(std::move(modelName)) {}

AirDropWindowsServer::~AirDropWindowsServer() { Stop(); }

void AirDropWindowsServer::SetMdnsIdentity(std::string nodeIdHex, std::uint32_t flags) {
    if (!nodeIdHex.empty()) nodeIdHex_ = std::move(nodeIdHex);
    flags_ = flags;
}

AirDropMdnsRecord AirDropWindowsServer::MdnsRecord() const {
    return AirDropMdnsRecord{ nodeIdHex_, port_, flags_ };
}

void AirDropWindowsServer::BroadcastMdnsPresenceOnce() {
#ifdef _WIN32
    SOCKET udp = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp == INVALID_SOCKET) return;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(5353);
    ::inet_pton(AF_INET, "224.0.0.251", &dst.sin_addr);
    const auto pkt = BuildMdnsAnnouncePacket(MdnsRecord(), "cuadernu.local");
    const int sent = ::sendto(udp, reinterpret_cast<const char*>(pkt.data()), static_cast<int>(pkt.size()), 0,
        reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    mdnsAnnounced_ = (sent == static_cast<int>(pkt.size()));
    ::closesocket(udp);
#endif
}

bool AirDropWindowsServer::Start(std::uint16_t preferredPort, bool bindAllInterfaces, std::uint16_t& outPort, std::string* outErr) {
    Stop();
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (outErr) *outErr = "WSAStartup fallo.";
        return false;
    }

    SOCKET s = ::socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        if (outErr) *outErr = "socket(AF_INET6) fallo.";
        return false;
    }
    DWORD v6Only = bindAllInterfaces ? 0u : 1u;
    ::setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6Only), sizeof(v6Only));

    sockaddr_in6 addr{};
    addr.sin6_family = AF_INET6;
    addr.sin6_addr = bindAllInterfaces ? in6addr_any : in6addr_loopback;
    addr.sin6_port = htons(preferredPort);
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        addr.sin6_port = 0;
        if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            ::closesocket(s);
            if (outErr) *outErr = "bind() IPv6 fallo para receptor AirDrop.";
            return false;
        }
    }
    int addrLen = sizeof(addr);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addrLen) == SOCKET_ERROR || ::listen(s, 8) == SOCKET_ERROR) {
        ::closesocket(s);
        if (outErr) *outErr = "listen() fallo para receptor AirDrop.";
        return false;
    }

    port_ = ntohs(addr.sin6_port);
    boundAllInterfaces_ = bindAllInterfaces;
    {
        std::lock_guard<std::mutex> lk(filesMtx_);
        peerApprovedAskQuota_.clear();
    }
    listenSock_ = static_cast<std::uintptr_t>(s);
    stopReq_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    if (bindAllInterfaces) {
        BroadcastMdnsPresenceOnce();
    }
    worker_ = std::thread(&AirDropWindowsServer::AcceptLoop, this);
    outPort = port_;
    return true;
#else
    (void)preferredPort; (void)bindAllInterfaces; (void)outPort;
    if (outErr) *outErr = "AirDropWindowsServer solo disponible en Windows.";
    return false;
#endif
}

void AirDropWindowsServer::Stop() {
    stopReq_.store(true, std::memory_order_release);
#ifdef _WIN32
    if (listenSock_ != ~static_cast<std::uintptr_t>(0)) {
        ::closesocket(static_cast<SOCKET>(listenSock_));
        listenSock_ = ~static_cast<std::uintptr_t>(0);
    }
#endif
    if (worker_.joinable()) worker_.join();
    running_.store(false, std::memory_order_release);
}

std::vector<AirDropReceivedFile> AirDropWindowsServer::DrainReceivedFiles() {
    std::lock_guard<std::mutex> lk(filesMtx_);
    std::vector<AirDropReceivedFile> out;
    out.swap(receivedFiles_);
    queuedBytes_ = 0;
    return out;
}

std::vector<WhiteboardGeometry::QuickInboxPhoto> AirDropWindowsServer::DrainReceivedPhotosForQuickTray() {
    std::lock_guard<std::mutex> lk(filesMtx_);
    std::vector<WhiteboardGeometry::QuickInboxPhoto> photos;
    std::vector<AirDropReceivedFile> remaining;
    std::size_t remBytes = 0;
    for (auto& f : receivedFiles_) {
        if (f.isImage) {
            WhiteboardGeometry::QuickInboxPhoto qp{};
            qp.filenameUtf8 = f.filenameUtf8;
            qp.mimeTypeUtf8 = "image/png";
            qp.sha256Hex = f.sha256Hex;
            qp.bytes = std::move(f.bytes);
            photos.push_back(std::move(qp));
        } else {
            remBytes += f.bytes.size();
            remaining.push_back(std::move(f));
        }
    }
    receivedFiles_.swap(remaining);
    queuedBytes_ = remBytes;
    return photos;
}

void AirDropWindowsServer::AcceptLoop() {
#ifdef _WIN32
    while (!stopReq_.load(std::memory_order_acquire)) {
        SOCKET srv = static_cast<SOCKET>(listenSock_);
        if (srv == INVALID_SOCKET) break;
        fd_set rfds{};
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        timeval tv{ 0, 80000 };
        if (::select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cli = ::accept(srv, nullptr, nullptr);
        if (cli == INVALID_SOCKET) continue;
        HandleClient(static_cast<std::uintptr_t>(cli));
        ::closesocket(cli);
    }
#endif
}

void AirDropWindowsServer::HandleClient(std::uintptr_t clientSock) {
#ifdef _WIN32
    SOCKET cli = static_cast<SOCKET>(clientSock);
    DWORD rcvTo = 3000;
    ::setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTo), sizeof(rcvTo));

    sockaddr_in6 peerAddr{};
    int peerAddrLen = sizeof(peerAddr);
    bool isLoopbackPeer = false;
    std::string peerKey = "unknown";
    if (::getpeername(cli, reinterpret_cast<sockaddr*>(&peerAddr), &peerAddrLen) == 0 &&
        peerAddr.sin6_family == AF_INET6) {
        isLoopbackPeer = (IN6_IS_ADDR_LOOPBACK(&peerAddr.sin6_addr) != 0) ||
            (IN6_IS_ADDR_V4MAPPED(&peerAddr.sin6_addr) != 0 &&
             peerAddr.sin6_addr.u.Byte[12] == 127u);
        static constexpr char kHex[] = "0123456789abcdef";
        peerKey.clear();
        peerKey.reserve(32u);
        for (int b = 0; b < 16; ++b) {
            const std::uint8_t v = peerAddr.sin6_addr.u.Byte[b];
            peerKey.push_back(kHex[(v >> 4) & 0x0Fu]);
            peerKey.push_back(kHex[v & 0x0Fu]);
        }
    }

    std::vector<std::uint8_t> raw;
    std::uint8_t buf[8192];
    std::size_t hdrEnd = std::string::npos;
    std::size_t expectedTotal = 0;
    int got = 0;
    while ((got = ::recv(cli, reinterpret_cast<char*>(buf), sizeof(buf), 0)) > 0) {
        raw.insert(raw.end(), buf, buf + got);
        if (hdrEnd == std::string::npos && raw.size() >= 4u) {
            const std::string_view sv(reinterpret_cast<const char*>(raw.data()), raw.size());
            const auto pos = sv.find("\r\n\r\n");
            if (pos != std::string_view::npos) {
                hdrEnd = pos;
                const std::string hdrLow = ToLowerAscii(std::string(sv.substr(0, hdrEnd)));
                const auto clPos = hdrLow.find("content-length:");
                if (clPos != std::string::npos) {
                    const std::size_t cl = static_cast<std::size_t>(std::strtoull(hdrLow.c_str() + clPos + 15, nullptr, 10));
                    expectedTotal = hdrEnd + 4u + (std::min<std::size_t>)(cl, 64u * 1024u * 1024u);
                } else {
                    expectedTotal = hdrEnd + 4u;
                }
            }
        }
        if (expectedTotal > 0 && raw.size() >= expectedTotal) break;
        if (raw.size() > 65u * 1024u * 1024u) break;
    }

    auto sendReply = [&](int status, const char* reason, const char* contentType, const std::vector<std::uint8_t>& body) {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << status << " " << reason << "\r\n"
            << "Content-Type: " << contentType << "\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Connection: close\r\n\r\n";
        const std::string hdr = oss.str();
        ::send(cli, hdr.data(), static_cast<int>(hdr.size()), 0);
        if (!body.empty()) {
            ::send(cli, reinterpret_cast<const char*>(body.data()), static_cast<int>(body.size()), 0);
        }
    };

    if (hdrEnd == std::string::npos) {
        sendReply(400, "Bad Request", "text/plain", {});
        return;
    }

    const std::string hdrStr(reinterpret_cast<const char*>(raw.data()), hdrEnd);
    const std::string reqLine = hdrStr.substr(0, hdrStr.find("\r\n"));
    const std::span<const std::uint8_t> bodySpan(raw.data() + hdrEnd + 4u, raw.size() - (hdrEnd + 4u));

    if (!pairingTokenUtf8_.empty()) {
        const std::string hdrLow = ToLowerAscii(hdrStr);
        const std::string keyHdr = "x-cuadernu-token:";
        const auto tPos = hdrLow.find(keyHdr);
        bool tokenOk = false;
        if (tPos != std::string::npos) {
            std::size_t vStart = tPos + keyHdr.size();
            while (vStart < hdrStr.size() && (hdrStr[vStart] == ' ' || hdrStr[vStart] == '\t')) ++vStart;
            std::size_t vEnd = hdrStr.find("\r\n", vStart);
            if (vEnd == std::string::npos) vEnd = hdrStr.size();
            const std::string candidate = hdrStr.substr(vStart, vEnd - vStart);
            if (candidate.size() == pairingTokenUtf8_.size()) {
                unsigned char diff = 0;
                for (std::size_t i = 0; i < candidate.size(); ++i) {
                    diff |= static_cast<unsigned char>(candidate[i] ^ pairingTokenUtf8_[i]);
                }
                tokenOk = (diff == 0);
            }
        }
        if (!tokenOk) {
            sendReply(401, "Unauthorized", "text/plain", {});
            return;
        }
    }

    if (reqLine.rfind("POST /Discover", 0) == 0) {
        DiscoverResponse resp{};
        resp.receiverComputerName = computerName_;
        resp.receiverModelName = modelName_;
        const std::string cap = R"({"Version":1})";
        resp.receiverMediaCapabilities.assign(cap.begin(), cap.end());
        sendReply(200, "OK", "application/octet-stream", EncodeDiscoverResponseBplist(resp));
        return;
    }

    if (reqLine.rfind("POST /Ask", 0) == 0) {
        AskRequest askReq{};
        std::string err;
        if (!DecodeAskRequestBplist(bodySpan, askReq, &err)) {
            sendReply(400, "Bad Request", "text/plain", {});
            return;
        }
        // Security gate: fail-closed on non-loopback LAN sockets whenever no explicit user askPolicy_ is registered
        const bool ok = askPolicy_ ? askPolicy_(askReq) : (!boundAllInterfaces_ && isLoopbackPeer);
        {
            std::lock_guard<std::mutex> lk(filesMtx_);
            if (ok) {
                if (!askReq.senderComputerName.empty()) {
                    lastSenderName_ = askReq.senderComputerName;
                    peerSenderName_[peerKey] = askReq.senderComputerName;
                }
                int& peerQuota = peerApprovedAskQuota_[peerKey];
                if (peerQuota < 16) ++peerQuota;
            }
        }
        AskResponse resp{};
        resp.accepted = ok;
        resp.receiverComputerName = computerName_;
        resp.receiverModelName = modelName_;
        if (!ok) resp.rejectReasonUtf8 = "Rechazado por politica de seguridad del receptor.";
        sendReply(ok ? 200 : 406, ok ? "OK" : "Not Acceptable", "application/octet-stream", EncodeAskResponseBplist(resp));
        return;
    }

    if (reqLine.rfind("POST /Upload", 0) == 0) {
        {
            std::lock_guard<std::mutex> lk(filesMtx_);
            const auto qIt = peerApprovedAskQuota_.find(peerKey);
            if (qIt == peerApprovedAskQuota_.end() || qIt->second <= 0) {
                sendReply(403, "Forbidden", "text/plain", {});
                return;
            }
            --(qIt->second);
        }
        std::vector<CpioEntry> entries;
        std::string err;
        if (!UnpackCpioGzip(bodySpan, entries, 64u * 1024u * 1024u, &err)) {
            sendReply(400, "Bad Request", "text/plain", {});
            return;
        }
        {
            std::lock_guard<std::mutex> lk(filesMtx_);
            constexpr std::size_t kMaxQueuedFiles = 64u;
            constexpr std::size_t kMaxQueuedBytes = 128u * 1024u * 1024u;
            for (auto& e : entries) {
                if (receivedFiles_.size() >= kMaxQueuedFiles ||
                    e.content.size() > kMaxQueuedBytes ||
                    queuedBytes_ > kMaxQueuedBytes - e.content.size()) {
                    sendReply(413, "Payload Too Large", "text/plain", {});
                    return;
                }
                AirDropReceivedFile rf{};
                rf.relativePathUtf8 = e.relativePath;
                rf.filenameUtf8 = BaseFilename(e.relativePath);
                const auto sIt = peerSenderName_.find(peerKey);
                rf.senderNameUtf8 = (sIt != peerSenderName_.end() && !sIt->second.empty()) ? sIt->second : lastSenderName_;
                rf.sha256Hex = CudocV2Storage::ComputeSha256Hex(e.content.data(), e.content.size());
                rf.isImage = IsImageFilename(rf.filenameUtf8);
                queuedBytes_ += e.content.size();
                rf.bytes = std::move(e.content);
                receivedFiles_.push_back(std::move(rf));
            }
        }
        sendReply(200, "OK", "text/plain", {});
        return;
    }

    sendReply(404, "Not Found", "text/plain", {});
#else
    (void)clientSock;
#endif
}

AirDropWindowsClient::AirDropWindowsClient(std::string hostIpv6, std::uint16_t port)
    : hostIpv6_(std::move(hostIpv6)), port_(port) {}

bool AirDropWindowsClient::PostBinary(
    std::string_view route,
    std::string_view contentType,
    std::span<const std::uint8_t> body,
    int& outStatus,
    std::vector<std::uint8_t>& outBody,
    std::string* outErr) const
{
    outStatus = 0;
    outBody.clear();
#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (outErr) *outErr = "WSAStartup fallo.";
        return false;
    }
    SOCKET s = ::socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        if (outErr) *outErr = "socket() cliente AirDrop fallo.";
        return false;
    }
    sockaddr_in6 dst{};
    dst.sin6_family = AF_INET6;
    dst.sin6_port = htons(port_);
    if (::inet_pton(AF_INET6, hostIpv6_.c_str(), &dst.sin6_addr) != 1) {
        ::closesocket(s);
        if (outErr) *outErr = "Direccion IPv6 invalida: " + hostIpv6_;
        return false;
    }
    if (::connect(s, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == SOCKET_ERROR) {
        ::closesocket(s);
        if (outErr) *outErr = "connect() fallo hacia receptor AirDrop.";
        return false;
    }

    std::ostringstream req;
    req << "POST " << route << " HTTP/1.1\r\n"
        << "Host: [" << hostIpv6_ << "]:" << port_ << "\r\n"
        << "Content-Type: " << contentType << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n";
    const std::string hdr = req.str();
    ::send(s, hdr.data(), static_cast<int>(hdr.size()), 0);
    if (!body.empty()) {
        ::send(s, reinterpret_cast<const char*>(body.data()), static_cast<int>(body.size()), 0);
    }

    std::vector<std::uint8_t> raw;
    std::uint8_t buf[8192];
    int got = 0;
    while ((got = ::recv(s, reinterpret_cast<char*>(buf), sizeof(buf), 0)) > 0) {
        raw.insert(raw.end(), buf, buf + got);
    }
    ::closesocket(s);

    const std::string_view sv(reinterpret_cast<const char*>(raw.data()), raw.size());
    const auto sep = sv.find("\r\n\r\n");
    if (sep == std::string_view::npos) {
        if (outErr) *outErr = "Respuesta HTTP incompleta.";
        return false;
    }
    const auto sp1 = sv.find(' ');
    if (sp1 != std::string_view::npos && sp1 + 4u <= sep) {
        outStatus = std::atoi(std::string(sv.substr(sp1 + 1u, 3u)).c_str());
    }
    outBody.assign(raw.begin() + static_cast<std::ptrdiff_t>(sep + 4u), raw.end());
    return true;
#else
    (void)route; (void)contentType; (void)body;
    if (outErr) *outErr = "Solo Windows.";
    return false;
#endif
}

bool AirDropWindowsClient::Discover(const DiscoverRequest& req, DiscoverResponse& outResp, std::string* outErr) const {
    const auto reqBytes = EncodeDiscoverRequestBplist(req);
    int status = 0;
    std::vector<std::uint8_t> respBody;
    if (!PostBinary("/Discover", "application/octet-stream", reqBytes, status, respBody, outErr)) return false;
    if (status != 200) {
        if (outErr) *outErr = "Discover devolvio HTTP " + std::to_string(status);
        return false;
    }
    return DecodeDiscoverResponseBplist(respBody, outResp, outErr);
}

bool AirDropWindowsClient::Ask(const AskRequest& req, AskResponse& outResp, std::string* outErr) const {
    const auto reqBytes = EncodeAskRequestBplist(req);
    int status = 0;
    std::vector<std::uint8_t> respBody;
    if (!PostBinary("/Ask", "application/octet-stream", reqBytes, status, respBody, outErr)) return false;
    if (!DecodeAskResponseBplist(respBody, outResp, outErr)) return false;
    if (status == 406) outResp.accepted = false;
    return (status == 200 || status == 406);
}

bool AirDropWindowsClient::Upload(std::span<const CpioEntry> entries, std::string* outErr) const {
    std::vector<std::uint8_t> gz;
    if (!PackCpioGzip(entries, gz, outErr)) return false;
    int status = 0;
    std::vector<std::uint8_t> respBody;
    if (!PostBinary("/Upload", "application/x-cpio", gz, status, respBody, outErr)) return false;
    if (status != 200) {
        if (outErr) *outErr = "Upload devolvio HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

} // namespace DocStudio::AirDropWin
