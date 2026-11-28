#include "../core/airdrop_windows_receiver.hpp"
#include "../core/whiteboard_and_geometry.hpp"
#include "../pdf/winrt_adapters.hpp"

#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;
using namespace DocStudio::AirDropWin;
using namespace DocStudio::WhiteboardGeometry;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    // 1. BLE AirDrop 22-byte discovery beacon encode/decode + contact hash + negative checks
    {
        BleAirDropBeacon b{};
        b.version = 0x01u;
        b.accountHash = ComputeContactHash16("estudiante@example.edu");
        b.phoneHash = ComputeContactHash16("+50688887777");
        b.emailHash = b.accountHash;
        b.email2Hash = 0x1234u;
        Check(b.accountHash != 0 && b.phoneHash != 0, "SHA-256 16-bit contact hashes computed");

        const auto pkt = EncodeBleAirDropBeacon(b, true);
        Check(pkt.size() == 22u && pkt[0] == 0x4Cu && pkt[1] == 0x00u && pkt[2] == 0x05u && pkt[3] == 0x12u,
              "BLE AirDrop beacon header exact (0x004C, type 0x05, len 0x12)");

        BleAirDropBeacon dec{};
        std::string err;
        Check(DecodeBleAirDropBeacon(pkt, dec, &err) &&
              dec.version == b.version && dec.accountHash == b.accountHash &&
              dec.phoneHash == b.phoneHash && dec.email2Hash == b.email2Hash,
              "BLE AirDrop beacon round-trip exact");

        // Negative: wrong company ID
        auto badCid = pkt;
        badCid[0] = 0x06u;
        Check(!DecodeBleAirDropBeacon(badCid, dec, &err), "Rejects non-0x004C BLE Company ID");
        // Negative: truncated packet
        Check(!DecodeBleAirDropBeacon(std::span<const std::uint8_t>(pkt.data(), 10u), dec, &err),
              "Rejects truncated BLE AirDrop beacon");
    }

    // 2. mDNS _airdrop._tcp.local. TXT record + RFC 6762 wire announce frame
    {
        AirDropMdnsRecord rec{ "a1b2c3d4e5f6", 8770u, kFlagsDefault };
        const auto txt = BuildMdnsTxtRecord(rec);
        Check(txt.size() == 1u && txt.at("flags") == "1019", "mDNS TXT contains exact flags=1019");
        AirDropMdnsRecord parsed{};
        Check(ParseMdnsTxtRecord(txt, "a1b2c3d4e5f6", 8770u, parsed) && parsed.flags == 1019u,
              "mDNS TXT parsed cleanly");
        const auto wire = BuildMdnsAnnouncePacket(rec, "cuadernu.local");
        Check(wire.size() > 64u && wire[2] == 0x84u && wire[7] == 3u,
              "mDNS RFC 6762 authoritative response frame built with PTR+SRV+TXT");
    }

    // 3. bplist00 & POSIX cpio (070707) + gzip round-trip + negative path-traversal & bomb security gates
    {
        AskRequest req{};
        req.senderId = "iphone_clase_01";
        req.senderComputerName = "iPhone de Clase";
        req.senderModelName = "iPhone16,2";
        req.files.push_back({ "pizarra_fisica.png", "./pizarra_fisica.png", "public.png", 1024u, false });
        const auto bp = EncodeAskRequestBplist(req);
        AskRequest dec{};
        std::string err;
        Check(DecodeAskRequestBplist(bp, dec, &err) &&
              dec.senderComputerName == "iPhone de Clase" &&
              dec.files.size() == 1u && dec.files[0].fileNameUtf8 == "pizarra_fisica.png",
              "bplist00 AskRequest encode/decode exact");

        // Negative: corrupted bplist header rejected
        const std::vector<std::uint8_t> junk(48, 0x55u);
        Check(!DecodeAskRequestBplist(junk, dec, &err), "Rejects corrupted bplist00 bytes");

        // Negative: path traversal blocked in cpio
        std::vector<CpioEntry> evil = { { "../../Windows/System32/evil.dll", { 1, 2, 3 }, 0100644u } };
        std::vector<std::uint8_t> gzEvil;
        Check(!PackCpioGzip(evil, gzEvil, &err), "PackCpioGzip rejects path traversal entry");

        // Negative: oversized decompression bomb cap enforced
        std::vector<CpioEntry> big = { { "big.bin", std::vector<std::uint8_t>(4096u, 0x41u), 0100644u } };
        std::vector<std::uint8_t> gzBig;
        Check(PackCpioGzip(big, gzBig, &err), "PackCpioGzip packed test payload");
        std::vector<CpioEntry> outEntries;
        Check(!UnpackCpioGzip(gzBig, outEntries, 1024u, &err), "UnpackCpioGzip enforces maxTotalBytes cap");
    }

    // 4. End-to-End Winsock2 IPv6 (::1) AirDrop Server <-> Client (/Discover, /Ask reject+accept, /Upload)
    //    feeding straight into CuadernU Quick Photo Tray & DocumentModel!
    {
        AirDropWindowsServer srv("CuadernU PC", "WindowsPC");
        std::uint16_t boundPort = 0;
        std::string err;
        Check(srv.Start(0, false /*loopback ::1*/, boundPort, &err) && boundPort != 0,
              "AirDropWindowsServer started on IPv6 ::1 port " + std::to_string(boundPort));

        AirDropWindowsClient cli("::1", boundPort);

        // /Discover
        DiscoverResponse dResp{};
        Check(cli.Discover({}, dResp, &err) && dResp.receiverComputerName == "CuadernU PC",
              "AirDrop /Discover succeeded over IPv6");

        // /Ask negative policy -> 406 rejected
        srv.SetAskPolicy([](const AskRequest&) { return false; });
        AskRequest askReq{};
        askReq.senderId = "peer_01";
        askReq.senderComputerName = "iPhone Clase";
        askReq.senderModelName = "iPhone";
        askReq.files.push_back({ "pizarra_atras.png", "./pizarra_atras.png", "public.png", 512u, false });
        AskResponse rejectResp{};
        Check(cli.Ask(askReq, rejectResp, &err) && !rejectResp.accepted,
              "AirDrop /Ask honors user rejection policy (HTTP 406)");

        // Negative: /Upload without prior approved /Ask MUST fail closed (HTTP 403)
        {
            std::vector<CpioEntry> unauth = { { "unapproved.txt", { 'x', 'y' }, 0100644u } };
            std::string unauthErr;
            Check(!cli.Upload(unauth, &unauthErr) && unauthErr.find("403") != std::string::npos,
                  "AirDrop /Upload without prior approved /Ask fails closed with HTTP 403 (" + unauthErr + ")");
        }

        // /Ask accept -> 200 -> /Upload real PNG whiteboard photo
        srv.SetAskPolicy([](const AskRequest&) { return true; });
        AskResponse acceptResp{};
        Check(cli.Ask(askReq, acceptResp, &err) && acceptResp.accepted,
              "AirDrop /Ask honors user accept policy (HTTP 200)");

        RasterImageBgra32 img{};
        img.width = 48;
        img.height = 32;
        img.pixels.assign(48u * 32u * 4u, 235u);
        std::vector<std::uint8_t> pngBytes;
        Check(WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, pngBytes) && !pngBytes.empty(), "Created valid PNG for AirDrop upload");

        std::vector<CpioEntry> up = { { "pizarra_atras.png", pngBytes, 0100644u } };
        Check(cli.Upload(up, &err), "AirDrop /Upload gzip+cpio transfer succeeded (" + err + ")");

        // Drain directly into CuadernU Quick Photo Tray & insert onto active page!
        const auto photos = srv.DrainReceivedPhotosForQuickTray();
        Check(photos.size() == 1u && photos[0].filenameUtf8 == "pizarra_atras.png" && photos[0].bytes.size() == pngBytes.size(),
              "AirDrop photo drained directly into Quick Photo Tray");

        const auto tray = ScanRecentPhotosForQuickTray(10u, &photos, nullptr, 96);
        Check(!tray.empty() && tray.front().fromWifiInbox && tray.front().filenameUtf8 == "pizarra_atras.png",
              "AirDrop photo ranked #1 in Quick Photo Tray with decoded thumbnail");

        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        CommandStack stack(0);
        const std::uint64_t oid = InsertQuickPhotoToDocument(doc, stack, { false, 0 }, tray.front(), true, { 64.0, 80.0 });
        Check(oid != 0 && doc.Pages()[0].objects.size() == 1u,
              "AirDrop photo inserted onto notebook page in 1 click");

        srv.Stop();
    }

    // 5. Honest Windows Bluetooth & AWDL capability probe (never fabricates raw AWDL when absent)
    {
        const auto hw = ProbeAwdlHardwareStatus();
        Check(hw.httpProtocolReady && hw.mdnsResponderReady && !hw.diagnosticUtf8.empty(),
              "ProbeAwdlHardwareStatus returns honest Windows radio diagnostic");
    }

    if (g_failures == 0) {
        std::cout << "[PASS] AirDropWindowsProtocolTest: BLE beacon, mDNS, bplist00, gzip+cpio, IPv6 Discover/Ask/Upload & Quick Photo Tray verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] AirDropWindowsProtocolTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
