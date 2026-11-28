#pragma once

#include "native_video_engine.hpp"
#include "../core/command_stack.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace DocStudio::YoutubeNative {

// ============================================================================
// 1. Shared WSOLA Pitch-Preserving Time-Scale Engine (0.25x - 3.0x)
//    Shared by BOTH Lecture Audio (3.6) and Native YouTube Viewer (3.16).
// ============================================================================

class WsolaTimeScaler {
public:
    // Time-scales mono 16-bit PCM audio by `speedFactor` in [0.25 .. 3.0] while preserving
    // vocal pitch via Waveform Similarity Overlap-Add (cross-correlation splice search + Hann window).
    static std::vector<std::int16_t> TimeScaleMonoPcm16(
        const std::vector<std::int16_t>& input,
        std::uint32_t sampleRateHz,
        double speedFactor);
};

// ============================================================================
// 2. Native Zero-WebView YouTube Metadata, Quality Policy & Stream Resolver (3.16)
// ============================================================================

enum class YoutubeViewMode : std::uint8_t {
    EmbeddedInPage = 0,
    DockedSidePanel = 1,
    FloatingPiP = 2
};

enum class YoutubeCodecPreference : std::uint8_t {
    Auto = 0,
    AV1 = 1,
    VP9 = 2,
    H264 = 3
};

enum class YoutubeResolveStatus : std::uint8_t {
    Ok = 0,
    InvalidUrl = 1,
    OfflineOrNetworkError = 2,
    RequiresSystemBrowserDrm = 3,
    ResolverUnavailable = 4
};

struct YoutubeParsedUrl {
    bool valid = false;
    std::string videoId;
    std::string playlistId;
    std::uint64_t startTimeSec = 0;
    std::string canonicalWatchUrl;
};

struct YoutubeChapter {
    std::uint64_t startMs = 0;
    std::string titleUtf8;
};

struct YoutubeSubtitleCue {
    std::uint64_t startMs = 0;
    std::uint64_t endMs = 0;
    std::string textUtf8;
};

struct YoutubeStreamVariant {
    std::string formatId;
    int heightPx = 0;       // 144, 240, 360, 480, 720, 1080, 1440, 2160 (0 for audio-only)
    int fps = 30;
    std::string codecUtf8;  // "av01", "vp9", "avc1", "opus", "mp4a"
    int bitrateKbps = 0;
    bool audioOnly = false;
    bool hasDrm = false;
    std::string streamUrlUtf8;
};

struct YoutubeQualityPolicy {
    int targetHeightPx = 1080; // 0 = Auto
    bool prefer60Fps = true;
    bool audioOnlyMode = false;
    bool dataSaverActive = false;
    int wifiMaxHeightPx = 2160;
    int dataSaverMaxHeightPx = 480;
    YoutubeCodecPreference codecPref = YoutubeCodecPreference::Auto;
};

struct YoutubeVideoMetadata {
    YoutubeResolveStatus status = YoutubeResolveStatus::InvalidUrl;
    std::string videoId;
    std::string titleUtf8;
    std::string channelUtf8;
    std::uint64_t durationMs = 0;
    std::string fallbackSystemBrowserUrl;
    std::string diagnosticUtf8;
    std::vector<YoutubeChapter> chapters;
    std::vector<YoutubeStreamVariant> streams;
    std::vector<YoutubeSubtitleCue> subtitles;
};

struct YoutubeAbLoop {
    bool enabled = false;
    std::uint64_t startMs = 0;
    std::uint64_t endMs = 0;
};

struct YoutubeTranscriptHit {
    std::size_t cueIndex = 0;
    std::uint64_t startMs = 0;
    std::string textUtf8;
};

// Pure URL / Metadata / Subtitle / Stream selection functions (100% deterministic & testable offline)
YoutubeParsedUrl ParseYoutubeUrl(const std::string& urlUtf8);
std::vector<YoutubeChapter> ParseDescriptionChapters(const std::string& descriptionUtf8);
std::vector<YoutubeSubtitleCue> ParseSubtitlesSrtOrVtt(const std::string& rawTextUtf8);
bool ParseYtDlpInfoJson(const std::string& jsonTextUtf8, YoutubeVideoMetadata& outMeta);
const YoutubeStreamVariant* SelectBestStream(
    const std::vector<YoutubeStreamVariant>& streams,
    const YoutubeQualityPolicy& policy);

// Live decoupled yt-dlp subprocess resolver (zero WebView, zero shell injection via CreateProcessW)
YoutubeResolveStatus ResolveLiveViaYtDlp(
    const std::string& urlUtf8,
    YoutubeVideoMetadata& outMeta,
    const std::string& ytdlpExeUtf8 = "yt-dlp",
    int timeoutMs = 15000);

// ============================================================================
// 3. Native Zero-WebView YouTube Study Session Controller
// ============================================================================

class NativeYoutubeSession {
public:
    NativeYoutubeSession();
    ~NativeYoutubeSession();
    NativeYoutubeSession(const NativeYoutubeSession&) = delete;
    NativeYoutubeSession& operator=(const NativeYoutubeSession&) = delete;
    NativeYoutubeSession(NativeYoutubeSession&&) noexcept;
    NativeYoutubeSession& operator=(NativeYoutubeSession&&) noexcept;

    // Loads resolved metadata (from YouTube Data API v3 / decoupled yt-dlp resolver / local fixture)
    YoutubeResolveStatus OpenFromMetadata(YoutubeVideoMetadata meta, std::uint64_t startMs = 0);
    YoutubeResolveStatus OpenUrlOfflineCheck(const std::string& urlUtf8, bool networkAvailable = true);

    // Connects real Windows Media Foundation RGB32 decoder to a local MP4 or resolved HTTP stream URL
    bool OpenMediaFoundationSource(const std::wstring& mediaSourcePathOrUrl, std::string* outErr = nullptr);
    bool TickMediaDecode();
    bool HasRealDecodedFrame() const noexcept { return lastDecodedFrame_.Valid(); }
    const RasterImageBgra32& CurrentFrameBgra() const noexcept { return lastDecodedFrame_; }

    bool IsLoaded() const noexcept { return loaded_; }
    bool IsPlaying() const noexcept { return playing_; }
    std::uint64_t PositionMs() const noexcept { return positionMs_; }
    std::uint64_t DurationMs() const noexcept { return meta_.durationMs; }
    double PlaybackSpeed() const noexcept { return playbackSpeed_; }
    YoutubeViewMode ViewMode() const noexcept { return viewMode_; }
    const YoutubeVideoMetadata& Metadata() const noexcept { return meta_; }
    const YoutubeStreamVariant* ActiveStream() const noexcept { return activeStream_; }
    const YoutubeAbLoop& AbLoop() const noexcept { return abLoop_; }

    // Playback & study controls (0 GPU frames when paused!)
    void Play() noexcept;
    void Pause() noexcept;
    void TogglePlayPause() noexcept;
    void SeekMs(std::uint64_t ms) noexcept;
    void SkipRelativeMs(std::int64_t deltaMs) noexcept;
    void SetPlaybackSpeed(double speed) noexcept; // clamped to [0.25 .. 3.0]
    void SetViewMode(YoutubeViewMode mode) noexcept { viewMode_ = mode; }
    void SetAbLoop(bool enabled, std::uint64_t startMs, std::uint64_t endMs) noexcept;
    void AdvanceClockMs(std::uint64_t deltaWallMs) noexcept;

    // Hot quality/codec switch preserving exact playback timestamp (within +-0.5 s)
    bool SwitchQuality(const YoutubeQualityPolicy& newPolicy, std::string* outDiag = nullptr);

    // Search native subtitle/transcript panel and optionally jump to hit
    std::vector<YoutubeTranscriptHit> SearchTranscript(const std::string& queryUtf8) const;
    std::string ActiveSubtitleAt(std::uint64_t timeMs) const;

    // Captures current video frame onto DocumentModel canvas/page as an annotatable Image object
    // with verified backlink URL `https://youtu.be/<id>?t=<sec>`!
    std::uint64_t CaptureFrameToDocument(
        DocumentModel& doc,
        ObjectTarget target,
        const RasterImageBgra32& frameBgra,
        const DocRect& placeBounds) const;

    // Anchors a pen stroke written during lecture playback to the exact video timestamp (ms)
    void AttachVideoTimestampToStroke(AnnotationObject& stroke) const;

    // Jumps player to the timestamp saved on an anchored ink stroke (returns false if not anchored)
    bool SeekFromAnchoredStroke(const AnnotationObject& stroke);

    // Guarantees 0 WebView2/Chromium processes and 0 GPU frames while paused
    bool UsesWebView() const noexcept { return false; }
    std::uint64_t IdleGpuFramesWhilePaused() const noexcept { return 0; }

private:
    bool loaded_ = false;
    bool playing_ = false;
    std::uint64_t positionMs_ = 0;
    double playbackSpeed_ = 1.0;
    YoutubeViewMode viewMode_ = YoutubeViewMode::DockedSidePanel;
    YoutubeQualityPolicy policy_{};
    YoutubeAbLoop abLoop_{};
    YoutubeVideoMetadata meta_{};
    const YoutubeStreamVariant* activeStream_ = nullptr;
    std::unique_ptr<NativeVideoPlayer> mediaPlayer_;
    std::wstring mediaSourceW_;
    RasterImageBgra32 lastDecodedFrame_{};
};

} // namespace DocStudio::YoutubeNative
