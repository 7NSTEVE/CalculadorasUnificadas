#pragma once

#include "whiteboard_and_geometry.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

namespace DocStudio::AirDropWin {

// ============================================================================
// 1. BLE AirDrop Discovery Beacon (Continuity Type 0x05, 22 bytes with CID)
// ============================================================================

struct BleAirDropBeacon {
    static constexpr std::uint16_t kVendorCompanyId = 0x004Cu;
    static constexpr std::uint8_t kTypeAirDrop = 0x05u;
    static constexpr std::uint8_t kBodyLength = 18u;
    static constexpr std::size_t kTotalLengthWithCid = 22u;

    std::uint8_t version = 0x01u;
    std::uint16_t accountHash = 0;
    std::uint16_t phoneHash = 0;
    std::uint16_t emailHash = 0;
    std::uint16_t email2Hash = 0;
};

struct BluetoothRadioProbe {
    bool apiAvailable = false;
    bool radioPresent = false;
    std::string detailUtf8;
};

struct AwdlHardwareProbe {
    bool bluetoothRadioPresent = false;
    bool mdnsResponderReady = true;
    bool httpProtocolReady = true;
    bool rawAwdlInterfaceAvailable = false;
    std::string activeWifiAdapterUtf8;
    std::string diagnosticUtf8;
};

std::uint16_t ComputeContactHash16(std::string_view normalizedContactUtf8);
std::vector<std::uint8_t> EncodeBleAirDropBeacon(const BleAirDropBeacon& beacon, bool includeCompanyId = true);
bool DecodeBleAirDropBeacon(std::span<const std::uint8_t> data, BleAirDropBeacon& outBeacon, std::string* outErr = nullptr);
BluetoothRadioProbe ProbeWindowsBluetoothRadio();
AwdlHardwareProbe ProbeAwdlHardwareStatus();

// ============================================================================
// 2. mDNS / DNS-SD Service Record (_airdrop._tcp.local., flags=1019)
// ============================================================================

inline constexpr std::uint32_t kFlagUrls       = 0x0001u;
inline constexpr std::uint32_t kFlagFiles      = 0x0002u;
inline constexpr std::uint32_t kFlagData       = 0x0004u;
inline constexpr std::uint32_t kFlagAsk        = 0x0008u;
inline constexpr std::uint32_t kFlagUpload     = 0x0010u;
inline constexpr std::uint32_t kFlagDiscover   = 0x0020u;
inline constexpr std::uint32_t kFlagPipelining = 0x0040u;
inline constexpr std::uint32_t kFlagMixedTypes = 0x0080u;
inline constexpr std::uint32_t kFlagsDefault   = 1019u; // 0x3FB standard AirDrop receiver flags

struct AirDropMdnsRecord {
    static constexpr const char* kServiceType = "_airdrop._tcp.local.";

    std::string nodeIdHex = "c0a84d12ef01";
    std::uint16_t port = 8770u;
    std::uint32_t flags = kFlagsDefault;
};

std::map<std::string, std::string> BuildMdnsTxtRecord(const AirDropMdnsRecord& rec);
bool ParseMdnsTxtRecord(
    const std::map<std::string, std::string>& txt,
    const std::string& instanceNodeId,
    std::uint16_t port,
    AirDropMdnsRecord& outRec);
std::vector<std::uint8_t> BuildMdnsAnnouncePacket(const AirDropMdnsRecord& rec, const std::string& hostNameLocal);

// ============================================================================
// 3. Binary Property List (bplist00) & POSIX cpio (odc 070707) + gzip Codec
// ============================================================================

struct BplistNode;
using BplistArray = std::vector<BplistNode>;
using BplistDict = std::vector<std::pair<std::string, BplistNode>>;

struct BplistNode {
    std::variant<bool, std::int64_t, std::string, std::vector<std::uint8_t>, BplistArray, BplistDict> value;
};

std::vector<std::uint8_t> EncodeBplist00(const BplistNode& root);
bool DecodeBplist00(std::span<const std::uint8_t> bytes, BplistNode& outRoot, std::string* outErr = nullptr);

struct AirDropFileMeta {
    std::string fileNameUtf8;
    std::string bomPathUtf8;
    std::string utiTypeUtf8 = "public.image";
    std::uint64_t sizeBytes = 0;
    bool isDirectory = false;
};

struct DiscoverRequest {
    std::vector<std::uint8_t> senderRecordData;
};

struct DiscoverResponse {
    std::string receiverComputerName;
    std::string receiverModelName;
    std::vector<std::uint8_t> receiverMediaCapabilities;
};

struct AskRequest {
    std::string senderId;
    std::string senderComputerName;
    std::string senderModelName;
    std::vector<AirDropFileMeta> files;
};

struct AskResponse {
    bool accepted = false;
    std::string receiverComputerName;
    std::string receiverModelName;
    std::string rejectReasonUtf8;
};

struct CpioEntry {
    std::string relativePath; // Sanitized: never contains "..", drive prefix, or leading slash
    std::vector<std::uint8_t> content;
    std::uint32_t mode = 0100644u;
};

std::vector<std::uint8_t> EncodeDiscoverRequestBplist(const DiscoverRequest& req);
bool DecodeDiscoverRequestBplist(std::span<const std::uint8_t> data, DiscoverRequest& outReq, std::string* outErr = nullptr);
std::vector<std::uint8_t> EncodeDiscoverResponseBplist(const DiscoverResponse& resp);
bool DecodeDiscoverResponseBplist(std::span<const std::uint8_t> data, DiscoverResponse& outResp, std::string* outErr = nullptr);

std::vector<std::uint8_t> EncodeAskRequestBplist(const AskRequest& req);
bool DecodeAskRequestBplist(std::span<const std::uint8_t> data, AskRequest& outReq, std::string* outErr = nullptr);
std::vector<std::uint8_t> EncodeAskResponseBplist(const AskResponse& resp);
bool DecodeAskResponseBplist(std::span<const std::uint8_t> data, AskResponse& outResp, std::string* outErr = nullptr);

bool PackCpioGzip(std::span<const CpioEntry> entries, std::vector<std::uint8_t>& outGzip, std::string* outErr = nullptr);
bool UnpackCpioGzip(
    std::span<const std::uint8_t> gzipBytes,
    std::vector<CpioEntry>& outEntries,
    std::size_t maxTotalBytes = 64u * 1024u * 1024u,
    std::string* outErr = nullptr);

// ============================================================================
// 4. Native Windows AirDrop HTTP/bplist00/gzip+cpio Server & Client
// ============================================================================

struct AirDropReceivedFile {
    std::string filenameUtf8;
    std::string relativePathUtf8;
    std::string senderNameUtf8;
    std::string sha256Hex;
    std::vector<std::uint8_t> bytes;
    bool isImage = false;
};

class AirDropWindowsServer {
public:
    using AskPolicyCallback = std::function<bool(const AskRequest&)>;

    explicit AirDropWindowsServer(std::string computerName = "CuadernU Windows", std::string modelName = "WindowsPC");
    ~AirDropWindowsServer();

    AirDropWindowsServer(const AirDropWindowsServer&) = delete;
    AirDropWindowsServer& operator=(const AirDropWindowsServer&) = delete;

    void SetAskPolicy(AskPolicyCallback cb) { askPolicy_ = std::move(cb); }
    void SetPairingToken(std::string tokenUtf8) { pairingTokenUtf8_ = std::move(tokenUtf8); }
    void SetMdnsIdentity(std::string nodeIdHex, std::uint32_t flags = kFlagsDefault);
    AirDropMdnsRecord MdnsRecord() const;

    // Starts dual-stack IPv6 (loopback ::1 for deterministic tests, or in6addr_any + mDNS announce on LAN)
    bool Start(std::uint16_t preferredPort, bool bindAllInterfaces, std::uint16_t& outPort, std::string* outErr = nullptr);
    void Stop();

    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    std::uint16_t Port() const noexcept { return port_; }
    bool MdnsAnnounced() const noexcept { return mdnsAnnounced_; }

    std::vector<AirDropReceivedFile> DrainReceivedFiles();
    std::vector<WhiteboardGeometry::QuickInboxPhoto> DrainReceivedPhotosForQuickTray();

private:
    void AcceptLoop();
    void HandleClient(std::uintptr_t clientSock);
    void BroadcastMdnsPresenceOnce();

    std::string computerName_;
    std::string modelName_;
    std::string nodeIdHex_ = "c0a84d12ef01";
    std::uint32_t flags_ = kFlagsDefault;
    AskPolicyCallback askPolicy_;
    std::string pairingTokenUtf8_;
    std::uint16_t port_ = 0;
    bool boundAllInterfaces_ = false;
    bool mdnsAnnounced_ = false;
    std::uintptr_t listenSock_ = ~static_cast<std::uintptr_t>(0);
    std::atomic<bool> running_{ false };
    std::atomic<bool> stopReq_{ false };
    std::thread worker_;
    mutable std::mutex filesMtx_;
    std::string lastSenderName_ = "AirDrop";
    std::map<std::string, std::string> peerSenderName_;
    std::map<std::string, int> peerApprovedAskQuota_;
    std::size_t queuedBytes_ = 0;
    std::vector<AirDropReceivedFile> receivedFiles_;
};

class AirDropWindowsClient {
public:
    AirDropWindowsClient(std::string hostIpv6 = "::1", std::uint16_t port = 8770u);

    bool Discover(const DiscoverRequest& req, DiscoverResponse& outResp, std::string* outErr = nullptr) const;
    bool Ask(const AskRequest& req, AskResponse& outResp, std::string* outErr = nullptr) const;
    bool Upload(std::span<const CpioEntry> entries, std::string* outErr = nullptr) const;

private:
    bool PostBinary(
        std::string_view route,
        std::string_view contentType,
        std::span<const std::uint8_t> body,
        int& outStatus,
        std::vector<std::uint8_t>& outBody,
        std::string* outErr) const;

    std::string hostIpv6_;
    std::uint16_t port_ = 8770u;
};

} // namespace DocStudio::AirDropWin
