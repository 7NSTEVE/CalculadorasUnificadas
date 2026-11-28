#include "../core/cudoc_v2/cudoc_v2.hpp"
#include "../core/whiteboard_and_geometry.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace DocStudio;
using namespace DocStudio::WhiteboardGeometry;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

std::string HttpPostLoopback(std::uint16_t port, const std::string& path, const std::string& body) {
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::closesocket(s);
        return {};
    }
    std::ostringstream req;
    req << "POST " << path << " HTTP/1.1\r\n"
        << "Host: 127.0.0.1\r\n"
        << "Content-Type: image/png\r\n"
        << "X-Filename: pizarra_fisica.png\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    const std::string wire = req.str();
    ::send(s, wire.data(), static_cast<int>(wire.size()), 0);
    std::string resp;
    char buf[1024];
    int n = 0;
    while ((n = ::recv(s, buf, sizeof(buf), 0)) > 0) resp.append(buf, n);
    ::closesocket(s);
    return resp;
}

} // namespace

int main() {
    // 1. Standard presets, unit conversions, per-page portrait/landscape, and infinite board +-1,000,000 pt
    {
        double w = 0, h = 0;
        Check(LookupPaperPresetPt("A4", w, h) && std::abs(w - 595.276) < 0.01 && std::abs(h - 841.890) < 0.01, "A4 preset exact pt");
        Check(LookupPaperPresetPt("Letter", w, h) && std::abs(w - 612.0) < 0.01 && std::abs(h - 792.0) < 0.01, "Letter preset exact pt");
        Check(LookupPaperPresetPt("16:9", w, h) && w > h, "16:9 preset landscape");
        Check(std::abs(ConvertToPoints(25.4, GeometryUnit::Mm) - 72.0) < 0.01, "25.4 mm == 72 pt");
        Check(std::abs(ConvertToPoints(2.54, GeometryUnit::Cm) - 72.0) < 0.01, "2.54 cm == 72 pt");
        Check(std::abs(ConvertToPoints(96.0, GeometryUnit::Px96) - 72.0) < 0.01, "96 px == 72 pt");

        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        {
            PageModel np{};
            np.pageId = doc.AllocatePageId();
            np.widthPt = 595.276;
            np.heightPt = 841.890;
            doc.MutablePages().push_back(std::move(np));
        }

        // Page 0: Portrait A4; Page 1: Custom 40 cm x Infinite vertical + Infinite horizontal board
        PageGeometryConfig cfg0{};
        cfg0.presetIdUtf8 = "A4";
        cfg0.landscape = false;
        ConfigurePageGeometry(doc.MutablePages()[0], cfg0);

        PageGeometryConfig cfg1{};
        cfg1.presetIdUtf8 = "Custom";
        cfg1.unit = GeometryUnit::Cm;
        cfg1.widthValue = 40.0;
        cfg1.heightValue = 30.0;
        cfg1.widthExtent = PageExtentMode::Infinite;
        cfg1.heightExtent = PageExtentMode::Infinite;
        ConfigurePageGeometry(doc.MutablePages()[1], cfg1);

        Check(doc.Pages()[0].widthPt < doc.Pages()[0].heightPt, "Page 0 portrait");
        Check(doc.Pages()[1].widthExtent == PageExtentMode::Infinite && doc.Pages()[1].heightExtent == PageExtentMode::Infinite,
              "Page 1 infinite both axes independent from Page 0");

        // Place strokes at -1,000,000 pt and +1,000,000 pt and verify lossless .cudoc v2 persistence
        AnnotationObject farNeg{};
        farNeg.id = doc.AllocateObjectId();
        farNeg.zOrder = doc.AllocateZOrder();
        farNeg.kind = ObjectKind::InkStroke;
        farNeg.layerId = doc.ActiveLayerId();
        farNeg.inkPoints = { { -1000000.25, -999999.5, 0.7f, 0, 0, 0 }, { -999950.25, -999980.5, 0.7f, 0, 0, 10 } };
        farNeg.RecomputeBounds();
        doc.AddPageObject(1, farNeg);

        AnnotationObject farPos{};
        farPos.id = doc.AllocateObjectId();
        farPos.zOrder = doc.AllocateZOrder();
        farPos.kind = ObjectKind::InkStroke;
        farPos.layerId = doc.ActiveLayerId();
        farPos.inkPoints = { { 1000000.75, 999990.125, 0.8f, 0, 0, 0 }, { 1000050.75, 1000010.125, 0.8f, 0, 0, 10 } };
        farPos.RecomputeBounds();
        doc.AddPageObject(1, farPos);

        const fs::path v2Path = fs::temp_directory_path() / "cuadernu_inf_board_v2_test.cudoc";
        std::string err;
        CudocV2SaveStats sm{};
        Check(CudocV2Storage::SaveIncremental(v2Path.wstring(), doc, &sm, &err), "Save infinite board .cudoc v2: " + err);
        DocumentModel loaded;
        Check(CudocV2Storage::LoadFromFile(v2Path.wstring(), loaded, &err), "Load infinite board .cudoc v2: " + err);
        Check(loaded.Pages().size() == 2u && loaded.Pages()[1].objects.size() == 2u, "Infinite board page/objects preserved");
        Check(std::abs(loaded.Pages()[1].objects[0].inkPoints[0].x - (-1000000.25)) < 1e-3, "64-bit coordinate -1,000,000.25 preserved");
        Check(std::abs(loaded.Pages()[1].objects[1].inkPoints[0].x - 1000000.75) < 1e-3, "64-bit coordinate +1,000,000.75 preserved");
        std::error_code ec;
        fs::remove(v2Path, ec);
    }

    // 2. Smart infinite-canvas PDF cuts avoid slicing formulas/images in half
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        auto& pg = doc.MutablePages()[0];
        pg.heightExtent = PageExtentMode::Infinite;

        AnnotationObject f0{};
        f0.id = doc.AllocateObjectId();
        f0.kind = ObjectKind::TextBox;
        f0.bounds = { 80.0, 60.0, 300.0, 80.0 };
        doc.AddPageObject(0, f0);

        AnnotationObject f1{};
        f1.id = doc.AllocateObjectId();
        f1.kind = ObjectKind::MathBlock;
        f1.bounds = { 80.0, 820.0, 260.0, 90.0 }; // Crosses naive y=877.89 cut line
        doc.AddPageObject(0, f1);

        AnnotationObject f2{};
        f2.id = doc.AllocateObjectId();
        f2.kind = ObjectKind::TextBox;
        f2.bounds = { 80.0, 1280.0, 300.0, 80.0 };
        doc.AddPageObject(0, f2);

        const auto slices = ComputeSmartInfinitePdfCuts(doc.Pages()[0], 595.276, 841.890, 24.0);
        Check(slices.size() >= 2u, "Smart PDF cutter splits tall board into >= 2 printable slices");
        bool slicedFormulaInHalf = false;
        for (const auto& sl : slices) {
            const double cutY = sl.worldRect.y + sl.worldRect.h;
            if (cutY > f1.bounds.y + 1.0 && cutY < (f1.bounds.y + f1.bounds.h - 1.0)) {
                slicedFormulaInHalf = true;
            }
        }
        Check(!slicedFormulaInHalf, "Smart PDF cut shifted above MathBlock to avoid slicing it in half");
    }

    // 3. Whiteboard photo + 50 anchored ink strokes: move, diagonal proportional/free resize,
    //    independent width/height stretch, non-destructive crop, rotate, flip, lock-as-background
    //    with 100% alignment AND < 16.7 ms latency!
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        AnnotationObject photo{};
        photo.id = doc.AllocateObjectId();
        photo.zOrder = doc.AllocateZOrder();
        photo.kind = ObjectKind::Image;
        photo.layerId = doc.ActiveLayerId();
        photo.bounds = { 100.0, 100.0, 400.0, 300.0 };
        photo.assetKey = doc.RegisterAsset(std::vector<std::uint8_t>(4096, 0xAB));
        const std::uint64_t photoId = photo.id;
        doc.AddPageObject(0, photo);

        // Anchor 50 strokes at distinct normalized coordinates (u, v) on the whiteboard photo
        std::vector<std::pair<std::uint64_t, std::pair<double, double>>> expectedUv;
        for (int i = 0; i < 50; ++i) {
            const double u0 = 0.1 + 0.015 * i;
            const double v0 = 0.15 + 0.012 * (i % 20);
            AnnotationObject st{};
            st.id = doc.AllocateObjectId();
            st.zOrder = doc.AllocateZOrder();
            st.kind = ObjectKind::InkStroke;
            st.layerId = doc.ActiveLayerId();
            st.inkPoints = {
                { 100.0 + u0 * 400.0, 100.0 + v0 * 300.0, 0.7f, 0, 0, 0 },
                { 100.0 + (u0 + 0.04) * 400.0, 100.0 + (v0 + 0.03) * 300.0, 0.8f, 0, 0, 12 }
            };
            st.RecomputeBounds();
            const std::uint64_t sid = st.id;
            doc.AddPageObject(0, st);
            auto& objs = doc.MutablePages()[0].objects;
            Check(AnchorStrokeToObject(objs.back(), objs[0]), "Anchor stroke " + std::to_string(i));
            expectedUv.push_back({ sid, { u0, v0 } });
        }

        const ObjectTarget tgt{ false, 0 };
        const auto t0 = std::chrono::steady_clock::now();
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::MoveBody, 35.0, -20.0), "MoveBody");
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::CornerBottomRight, 80.0, 40.0, EdgeHandleMode::ResizeIndependentAxis, true), "Diagonal proportional resize");
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::EdgeRight, 50.0, 0.0, EdgeHandleMode::ResizeIndependentAxis), "Independent width stretch");
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::EdgeBottom, 0.0, -30.0, EdgeHandleMode::ResizeIndependentAxis), "Independent height shrink");
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::RotateHandle, 0.0, 0.0, EdgeHandleMode::ResizeIndependentAxis, true, true, 16.0), "Rotate snapped to 15 deg");
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        Check(elapsedMs < 16.7, "5 chained transforms + 50 anchored strokes < 16.7 ms (got " + std::to_string(elapsedMs) + " ms)");

        const auto& parentAfter = doc.Pages()[0].objects[0];
        Check(std::abs(parentAfter.rotationDeg - 15.0) < 1e-6, "Rotation snapped to exact 15.0 deg");
        double maxErr = 0.0;
        for (std::size_t i = 0; i < expectedUv.size(); ++i) {
            const auto& st = doc.Pages()[0].objects[i + 1u];
            const DocPoint want = ObjectLocalNormToWorld(parentAfter, expectedUv[i].second.first, expectedUv[i].second.second);
            const double err = std::hypot(st.inkPoints[0].x - want.x, st.inkPoints[0].y - want.y);
            if (err > maxErr) maxErr = err;
        }
        Check(maxErr < 1e-5, "100% geometric alignment of 50 anchored ink strokes (maxErr=" + std::to_string(maxErr) + ")");

        // Non-destructive crop preserves original assetKey & modifies imageCrop.left
        const std::string assetBeforeCrop = parentAfter.assetKey;
        Check(ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::EdgeLeft, 40.0, 0.0, EdgeHandleMode::NonDestructiveCrop), "Non-destructive crop");
        Check(doc.Pages()[0].objects[0].assetKey == assetBeforeCrop && doc.Pages()[0].objects[0].imageCrop.left > 0.05,
              "Non-destructive crop updated imageCrop.left without touching original asset");

        // Flip preserves alignment
        Check(FlipObjectWithAnchoredInk(doc, tgt, photoId, true), "Horizontal flip with anchored ink");

        // Lock as background prevents accidental move
        Check(SetObjectLockedAsBackground(doc, tgt, photoId, true), "Lock photo as background");
        Check(!ApplyImageTransformHandle(doc, tgt, photoId, TransformHandle::MoveBody, 25.0, 25.0),
              "Locked background photo rejects accidental move drag");
    }

    // 4. 4-point perspective homography rectification + Whiteboard lighting filter
    {
        // Build a synthetic classroom image with a bright tilted trapezoid whiteboard on a dark wall
        RasterImageBgra32 src{};
        src.width = 200;
        src.height = 150;
        src.pixels.assign(static_cast<std::size_t>(src.width) * src.height * 4u, 30u);
        for (int y = 0; y < src.height; ++y) {
            for (int x = 0; x < src.width; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * src.width + x) * 4u;
                // Whiteboard area inside trapezoid [40..160]x[25..125] with uneven shadow gradient
                if (x >= 35 && x <= 165 && y >= 20 && y <= 130) {
                    const std::uint8_t bg = static_cast<std::uint8_t>(145 + (x * 55) / 200);
                    // Draw a dark blue marker line across the middle
                    if (std::abs(y - 75) <= 3 && x >= 60 && x <= 140) {
                        src.pixels[idx + 0] = 170; src.pixels[idx + 1] = 40; src.pixels[idx + 2] = 20; src.pixels[idx + 3] = 255;
                    } else {
                        src.pixels[idx + 0] = bg; src.pixels[idx + 1] = bg; src.pixels[idx + 2] = bg; src.pixels[idx + 3] = 255;
                    }
                } else {
                    src.pixels[idx + 3] = 255;
                }
            }
        }
        const DocPoint corners[4] = { { 42, 24 }, { 158, 30 }, { 162, 122 }, { 38, 118 } };
        RasterImageBgra32 rect{};
        Check(RectifyWhiteboardPerspectiveBgra32(src, corners, 160, 100, rect), "4-point homography rectification succeeded");
        Check(rect.width == 160 && rect.height == 100 && rect.pixels.size() == 160u * 100u * 4u, "Rectified dimensions exact");

        RasterImageBgra32 clean{};
        Check(EnhanceWhiteboardBgra32(rect, WhiteboardFilterMode::WhiteboardClean, 0.9, clean), "Whiteboard lighting filter succeeded");
        // Verify background corner is lifted toward bright white while center marker remains distinct
        const std::size_t cornerIdx = (10u * 160u + 10u) * 4u;
        const std::size_t markerIdx = (50u * 160u + 80u) * 4u;
        const int bgLum = (clean.pixels[cornerIdx] + clean.pixels[cornerIdx + 1] + clean.pixels[cornerIdx + 2]) / 3;
        const int mkLum = (clean.pixels[markerIdx] + clean.pixels[markerIdx + 1] + clean.pixels[markerIdx + 2]) / 3;
        Check(bgLum > 220 && mkLum < bgLum - 40,
              "Whiteboard filter normalized glare/shadows (bgLum=" + std::to_string(bgLum) + ", mkLum=" + std::to_string(mkLum) + ")");
    }

    // 5. Local Wi-Fi Quick Inbox Receiver (token security + < 2s loopback photo upload)
    {
        WhiteboardQuickInboxServer srv;
        std::string token, err;
        std::uint16_t port = 0;
        Check(srv.Start(0, token, port, &err) && port != 0 && !token.empty(), "QuickInboxServer started on loopback: " + err);

        const std::string badResp = HttpPostLoopback(port, "/upload?token=wrongtoken", "FAKEPNGDATA");
        Check(badResp.find("401") != std::string::npos, "QuickInboxServer rejects unauthorized token with HTTP 401");

        const auto t0 = std::chrono::steady_clock::now();
        const std::string okResp = HttpPostLoopback(port, "/upload?token=" + token, std::string(1024, 'P'));
        const auto t1 = std::chrono::steady_clock::now();
        const double transferMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        Check(okResp.find("200 OK") != std::string::npos && transferMs < 2000.0,
              "QuickInboxServer accepted authorized photo in " + std::to_string(transferMs) + " ms (< 2000 ms)");

        const auto received = srv.DrainReceivedPhotos();
        Check(received.size() == 1u && received[0].bytes.size() == 1024u && received[0].sha256Hex.size() == 64u,
              "Received photo drained with exact bytes and SHA-256");
        const std::string qrPayload = srv.PairingQrPayloadUtf8();
        Check(qrPayload.find("/upload?token=" + token) != std::string::npos,
              "PairingQrPayloadUtf8 exposes valid token upload URL: " + qrPayload);
        Check(!WhiteboardQuickInboxServer::DetectBestLanIpv4Utf8().empty(),
              "DetectBestLanIpv4Utf8 returns valid IPv4 string");
        srv.Stop();
    }

    // 6. Quick Photo Tray (Camera shortcut + top 7-10 most recent photos -> 1-click insert to page or whiteboard)
    {
        namespace fs = std::filesystem;
        const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_quick_photo_tray_test";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);

        // Create 12 synthetic valid PNG photos with staggered timestamps
        const auto baseTime = fs::file_time_type::clock::now();
        for (int i = 0; i < 12; ++i) {
            RasterImageBgra32 img{};
            img.width = 40;
            img.height = 30;
            img.pixels.assign(static_cast<std::size_t>(img.width) * img.height * 4u, 220u);
            for (int y = 10; y < 20; ++y) {
                for (int x = 5; x < 35; ++x) {
                    const std::size_t p = (static_cast<std::size_t>(y) * img.width + x) * 4u;
                    img.pixels[p + 0] = static_cast<std::uint8_t>(20 + i * 15);
                    img.pixels[p + 1] = 30;
                    img.pixels[p + 2] = 40;
                    img.pixels[p + 3] = 255;
                }
            }
            std::vector<std::uint8_t> png;
            Check(WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, png) && !png.empty(), "Encoded test PNG #" + std::to_string(i));
            const fs::path fpath = tmpDir / ("pizarra_" + std::to_string(100 + i) + ".png");
            std::ofstream ofs(fpath, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
            ofs.close();
            fs::last_write_time(fpath, baseTime + std::chrono::seconds(i * 10), ec);
        }

        const std::vector<fs::path> searchDirs = { tmpDir };
        const auto recent = ScanRecentPhotosForQuickTray(10, nullptr, &searchDirs, 96);
        Check(recent.size() == 10u, "Quick photo tray capped to 10 most recent photos (got " + std::to_string(recent.size()) + ")");
        if (recent.size() == 10u) {
            Check(recent.front().filenameUtf8 == "pizarra_111.png",
                  "Newest photo is slot #1 (got " + recent.front().filenameUtf8 + ")");
            Check(recent.back().filenameUtf8 == "pizarra_102.png",
                  "10th newest photo is slot #10 (got " + recent.back().filenameUtf8 + ")");
            Check(recent.front().thumbnailBgra.Valid() && recent.front().thumbnailBgra.width <= 96,
                  "Decoded WIC thumbnail ready for instant grid rendering");

            // Insert 1-click onto Paginated notebook page + undo verification
            DocumentModel doc;
            doc.ResetToBlank(DocumentMode::PaginatedPdf);
            CommandStack stack(0);
            const std::uint64_t oidPage = InsertQuickPhotoToDocument(doc, stack, { false, 0 }, recent.front(), true, { 60.0, 80.0 });
            Check(oidPage != 0 && doc.Pages()[0].objects.size() == 1u && doc.Pages()[0].objects[0].kind == ObjectKind::Image,
                  "1-click quick photo inserted onto paginated notebook with whiteboard clean");
            Check(stack.Undo(doc) && doc.Pages()[0].objects.empty(), "Quick photo insertion cleanly undoable (Ctrl+Z)");

            // Insert 1-click onto Infinite whiteboard canvas
            doc.ResetToBlank(DocumentMode::InfiniteCanvas);
            const std::uint64_t oidCanvas = InsertQuickPhotoToDocument(doc, stack, { true, 0 }, recent[1], false, { 120.0, 140.0 });
            Check(oidCanvas != 0 && doc.CanvasObjects().size() == 1u,
                  "1-click quick photo inserted onto infinite whiteboard");
        }
        fs::remove_all(tmpDir, ec);
    }

    if (g_failures == 0) {
        std::cout << "[PASS] WhiteboardAndGeometryTest: all 3.2-bis & 3.1 gates verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] WhiteboardAndGeometryTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
