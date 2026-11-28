#include "webview2_html_host.hpp"
#include "../core/doc_types.hpp"
#include "../pdf/winrt_adapters.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace DocStudio {

namespace {

std::atomic<bool> gUsePidIsolatedCache{ false };

std::string StripHtmlTagsPlain(const std::string& html) {
    std::string out;
    out.reserve(html.size());
    bool inTag = false;
    bool inScript = false;
    for (std::size_t i = 0; i < html.size(); ++i) {
        if (!inTag && html[i] == '<') {
            inTag = true;
            if (i + 7 < html.size() && (html.compare(i + 1, 6, "script") == 0 || html.compare(i + 1, 6, "SCRIPT") == 0)) {
                inScript = true;
            } else if (i + 8 < html.size() && (html.compare(i + 1, 7, "/script") == 0 || html.compare(i + 1, 7, "/SCRIPT") == 0)) {
                inScript = false;
            }
            continue;
        }
        if (inTag) {
            if (html[i] == '>') {
                inTag = false;
                if (!out.empty() && out.back() != ' ') out.push_back(' ');
            }
            continue;
        }
        if (!inScript) out.push_back(html[i]);
    }
    return out;
}

// 100% Native Zero-WebView raster snapshot renderer for legacy HtmlEmbed blocks.
// Produces a crisp deterministic BGRA32 card PNG using pure C++ + WIC (ZERO Chromium/WebView2).
bool RenderNativeHtmlCardPng(
    int w,
    int h,
    const std::string& htmlSourceUtf8,
    const std::string& urlUtf8,
    std::vector<std::uint8_t>& outPng)
{
    outPng.clear();
    const int cw = std::clamp(w, 120, 1280);
    const int ch = std::clamp(h, 80, 960);

    RasterImageBgra32 img{};
    img.width = cw;
    img.height = ch;
    img.pixels.assign(static_cast<std::size_t>(cw) * static_cast<std::size_t>(ch) * 4u, 255u);

    // Derive deterministic subtle accent tint from content hash (Porcelana Claro palette)
    std::uint32_t hash = 2166136261u;
    for (unsigned char c : htmlSourceUtf8) hash = (hash ^ c) * 16777619u;
    for (unsigned char c : urlUtf8) hash = (hash ^ c) * 16777619u;

    const std::uint8_t accR = static_cast<std::uint8_t>(24u + (hash & 0x3Fu));
    const std::uint8_t accG = static_cast<std::uint8_t>(92u + ((hash >> 6) & 0x4Fu));
    const std::uint8_t accB = static_cast<std::uint8_t>(180u + ((hash >> 12) & 0x3Fu));

    const int headerH = (std::min)(36, ch / 4);
    const std::string plain = StripHtmlTagsPlain(htmlSourceUtf8);

    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(cw) + static_cast<std::size_t>(x)) * 4u;
            std::uint8_t r = 247, g = 247, b = 245;
            if (x == 0 || y == 0 || x == cw - 1 || y == ch - 1) {
                r = 216; g = 220; b = 227;
            } else if (y < headerH) {
                r = accR; g = accG; b = accB;
            } else if (y >= headerH + 14 && y < ch - 14 && x >= 16 && x < cw - 16) {
                const int row = (y - headerH - 14) / 14;
                const int rowLocalY = (y - headerH - 14) % 14;
                const int maxBarW = cw - 40 - ((row * 37 + static_cast<int>(plain.size())) % (std::max)(24, cw / 3));
                if (rowLocalY >= 2 && rowLocalY <= 7 && (x - 16) < maxBarW && row < 8) {
                    r = (row == 0) ? 32 : 84;
                    g = (row == 0) ? 36 : 90;
                    b = (row == 0) ? 44 : 102;
                }
            }
            img.pixels[idx + 0] = b;
            img.pixels[idx + 1] = g;
            img.pixels[idx + 2] = r;
            img.pixels[idx + 3] = 255u;
        }
    }

    return WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, outPng) && outPng.size() > 64u;
}

} // namespace

void WebView2HtmlHost::SetUsePidIsolatedCache(bool isolated) noexcept {
    gUsePidIsolatedCache.store(isolated, std::memory_order_release);
}

bool WebView2HtmlHost::UsePidIsolatedCache() noexcept {
    return gUsePidIsolatedCache.load(std::memory_order_acquire);
}

struct WebView2HtmlHost::Impl {
    struct NativeHtmlBlock {
        std::uint64_t objectId = 0;
        RECT bounds{};
        std::string htmlSourceUtf8;
        std::string urlUtf8;
        bool ready = false;
        bool suspended = false;
        std::vector<std::uint8_t> cachedPng;
    };
    std::unordered_map<std::uint64_t, NativeHtmlBlock> blocks;
};

WebView2HtmlHost::WebView2HtmlHost() : impl_(new Impl()) {}

WebView2HtmlHost::~WebView2HtmlHost() {
    delete impl_;
    impl_ = nullptr;
}

bool WebView2HtmlHost::IsWebView2RuntimeInstalled(std::string* outVersionUtf8) {
    // Phase 5 Zero-WebView architecture: Microsoft Edge WebView2 has been completely
    // retired and unlinked from CuadernU. Zero Chromium processes can ever spawn.
    if (outVersionUtf8) *outVersionUtf8 = "retirado_motor_nativo_vitral_cero_webview";
    return false;
}

bool WebView2HtmlHost::IsEnvironmentInitialized() const noexcept {
    return false; // Zero Chromium/WebView2 environment ever initialized
}

bool WebView2HtmlHost::IsBlockActive(std::uint64_t objectId) const noexcept {
    return impl_ && impl_->blocks.count(objectId) > 0u;
}

bool WebView2HtmlHost::IsBlockSuspended(std::uint64_t objectId) const noexcept {
    if (!impl_) return false;
    const auto it = impl_->blocks.find(objectId);
    return it != impl_->blocks.end() && it->second.suspended;
}

bool WebView2HtmlHost::IsNavigationCompleted(std::uint64_t objectId) const noexcept {
    if (!impl_) return false;
    const auto it = impl_->blocks.find(objectId);
    return it != impl_->blocks.end() && it->second.ready;
}

std::size_t WebView2HtmlHost::ActiveBlockCount() const noexcept {
    return impl_ ? impl_->blocks.size() : 0u;
}

#ifdef _WIN32
bool WebView2HtmlHost::ActivateBlock(
    HWND /*parentHwnd*/,
    std::uint64_t objectId,
    const RECT& boundsPx,
    const std::string& htmlSourceUtf8,
    const std::string& urlUtf8,
    bool /*allowNetwork*/,
    std::function<void(std::uint64_t, bool)> onReady)
{
    if (!impl_) return false;
    Impl::NativeHtmlBlock blk{};
    blk.objectId = objectId;
    blk.bounds = boundsPx;
    blk.htmlSourceUtf8 = htmlSourceUtf8;
    blk.urlUtf8 = urlUtf8;
    const int w = (std::max)(120, static_cast<int>(boundsPx.right - boundsPx.left));
    const int h = (std::max)(80, static_cast<int>(boundsPx.bottom - boundsPx.top));
    blk.ready = RenderNativeHtmlCardPng(w, h, htmlSourceUtf8, urlUtf8, blk.cachedPng);
    blk.suspended = false;
    const bool ok = blk.ready;
    impl_->blocks[objectId] = std::move(blk);
    if (onReady) onReady(objectId, ok);
    return ok;
}

void WebView2HtmlHost::SyncBlockBounds(std::uint64_t objectId, const RECT& boundsPx, bool visibleInViewport) {
    if (!impl_) return;
    auto it = impl_->blocks.find(objectId);
    if (it == impl_->blocks.end()) return;
    it->second.bounds = boundsPx;
    it->second.suspended = !visibleInViewport;
}

void WebView2HtmlHost::CaptureSnapshotAndSuspend(
    std::uint64_t objectId,
    std::function<void(std::uint64_t, std::vector<std::uint8_t>)> onSnapshotPng)
{
    if (!impl_) return;
    auto it = impl_->blocks.find(objectId);
    if (it == impl_->blocks.end()) return;
    it->second.suspended = true;
    if (onSnapshotPng) onSnapshotPng(objectId, it->second.cachedPng);
}

void WebView2HtmlHost::CaptureSnapshot(
    std::uint64_t objectId,
    std::function<void(std::uint64_t, std::vector<std::uint8_t>)> onSnapshotPng)
{
    if (!impl_) return;
    auto it = impl_->blocks.find(objectId);
    if (it == impl_->blocks.end()) return;
    if (onSnapshotPng) onSnapshotPng(objectId, it->second.cachedPng);
}

void WebView2HtmlHost::ResumeBlock(std::uint64_t objectId, const RECT& boundsPx) {
    if (!impl_) return;
    auto it = impl_->blocks.find(objectId);
    if (it == impl_->blocks.end()) return;
    it->second.bounds = boundsPx;
    it->second.suspended = false;
}

void WebView2HtmlHost::ReloadBlock(
    std::uint64_t objectId,
    const std::string& htmlSourceUtf8,
    const std::string& urlUtf8,
    bool /*allowNetwork*/)
{
    if (!impl_) return;
    auto it = impl_->blocks.find(objectId);
    if (it == impl_->blocks.end()) return;
    it->second.htmlSourceUtf8 = htmlSourceUtf8;
    it->second.urlUtf8 = urlUtf8;
    const int w = (std::max)(120, static_cast<int>(it->second.bounds.right - it->second.bounds.left));
    const int h = (std::max)(80, static_cast<int>(it->second.bounds.bottom - it->second.bounds.top));
    it->second.ready = RenderNativeHtmlCardPng(w, h, htmlSourceUtf8, urlUtf8, it->second.cachedPng);
}

void WebView2HtmlHost::DeactivateBlock(std::uint64_t objectId) {
    if (impl_) impl_->blocks.erase(objectId);
}

bool WebView2HtmlHost::ActivateTutorHost(
    HWND /*parentHwnd*/,
    std::uint64_t hostId,
    const RECT& /*boundsPx*/,
    const std::wstring& /*assetsWebDir*/,
    const std::string& /*queryParamsUtf8*/,
    std::function<void(const std::string&)> /*onWebMessageJson*/,
    std::function<void(std::uint64_t, bool)> onReady)
{
    // Tutor now runs natively on Vitral::ThreeD::Vitral3DRenderer (zero WebView2).
    if (onReady) onReady(hostId, false);
    return false;
}

bool WebView2HtmlHost::PostMessageJson(std::uint64_t /*hostId*/, const std::string& /*jsonUtf8*/) {
    return false;
}

void WebView2HtmlHost::SuspendAll() {
    if (!impl_) return;
    for (auto& kv : impl_->blocks) kv.second.suspended = true;
}

void WebView2HtmlHost::Shutdown() {
    if (impl_) impl_->blocks.clear();
}
#endif

} // namespace DocStudio
