#include "../media/youtube_native_engine.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;
using namespace DocStudio::YoutubeNative;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

double EstimateZeroCrossingFreqHz(const std::vector<std::int16_t>& pcm, std::uint32_t sr) {
    if (pcm.size() < 200u) return 0.0;
    std::size_t crossings = 0;
    const std::size_t start = pcm.size() / 10u;
    const std::size_t end = pcm.size() - start;
    for (std::size_t i = start + 1; i < end; ++i) {
        if ((pcm[i - 1] < 0 && pcm[i] >= 0) || (pcm[i - 1] > 0 && pcm[i] <= 0)) {
            ++crossings;
        }
    }
    const double durSec = static_cast<double>(end - start) / static_cast<double>(sr);
    return (durSec > 0.0) ? (static_cast<double>(crossings) / (2.0 * durSec)) : 0.0;
}

} // namespace

int main() {
    // 1. Shared WSOLA pitch-preserving time-scaler (0.5x .. 3.0x)
    {
        const std::uint32_t sr = 16000;
        const double freqHz = 440.0;
        const std::size_t numSamples = sr; // 1.0 second pure sine tone
        std::vector<std::int16_t> sine(numSamples);
        for (std::size_t i = 0; i < numSamples; ++i) {
            sine[i] = static_cast<std::int16_t>(18000.0 * std::sin(2.0 * 3.14159265358979323846 * freqHz * i / sr));
        }

        for (double speed : { 0.5, 1.5, 2.0, 3.0 }) {
            const auto scaled = WsolaTimeScaler::TimeScaleMonoPcm16(sine, sr, speed);
            const double expectedLen = static_cast<double>(numSamples) / speed;
            const double lenRatioErr = std::abs(static_cast<double>(scaled.size()) - expectedLen) / expectedLen;
            const double estFreq = EstimateZeroCrossingFreqHz(scaled, sr);
            const double pitchErrPct = 100.0 * std::abs(estFreq - freqHz) / freqHz;
            Check(lenRatioErr < 0.12, "WSOLA length matches 1/speed at " + std::to_string(speed) + "x (err=" + std::to_string(lenRatioErr) + ")");
            Check(pitchErrPct < 8.0, "WSOLA preserves 440 Hz vocal pitch at " + std::to_string(speed) + "x (est=" + std::to_string(estFreq) + " Hz)");
        }
    }

    // 2. URL parser, description chapters, SRT/VTT captions, yt-dlp JSON stream selection & DRM fallback
    {
        const auto u1 = ParseYoutubeUrl("https://youtu.be/abcDEF_1234?t=1m35s");
        Check(u1.valid && u1.videoId == "abcDEF_1234" && u1.startTimeSec == 95u, "Short youtu.be URL + 1m35s parsed");

        const auto u2 = ParseYoutubeUrl("https://www.youtube.com/watch?v=xyz98765432&list=PL_FISICA3&t=120");
        Check(u2.valid && u2.videoId == "xyz98765432" && u2.playlistId == "PL_FISICA3" && u2.startTimeSec == 120u,
              "Watch URL + playlist + timestamp parsed");

        const auto uBad = ParseYoutubeUrl("https://example.com/not-youtube");
        Check(!uBad.valid, "Non-YouTube URL rejected cleanly");

        const auto chapters = ParseDescriptionChapters("00:00 Introduccion\n04:30 Ley de Faraday\n1:02:10 Inductancia mutua");
        Check(chapters.size() == 3u && chapters[1].startMs == 270000ULL && chapters[2].startMs == 3730000ULL,
              "Video chapters parsed including HH:MM:SS");

        const std::string vtt =
            "WEBVTT\n\n"
            "00:00:10.000 --> 00:00:15.500\n"
            "La ley de Lenz indica el sentido de la corriente inducida.\n\n"
            "00:01:02.000 --> 00:01:08.000\n"
            "Ahora resolvemos la integral de flujo magnetico.\n";
        const auto cues = ParseSubtitlesSrtOrVtt(vtt);
        Check(cues.size() == 2u && cues[0].startMs == 10000ULL && cues[1].startMs == 62000ULL, "WebVTT captions parsed");

        const std::string ytdlpJson = R"({
            "id": "abcDEF_1234",
            "title": "Fisica III - Induccion Electromagnetica",
            "uploader": "Catedra Fisica TEC",
            "duration": 1800,
            "description": "00:00 Inicio\n12:00 Ejemplo de bobina",
            "formats": [
                { "format_id": "18", "height": 360, "fps": 30, "vcodec": "avc1", "tbr": 600, "url": "https://cdn/360" },
                { "format_id": "248", "height": 1080, "fps": 60, "vcodec": "vp9", "tbr": 3400, "url": "https://cdn/1080" },
                { "format_id": "313", "height": 2160, "fps": 60, "vcodec": "av01", "tbr": 9800, "url": "https://cdn/4k" },
                { "format_id": "251", "height": 0, "fps": 0, "vcodec": "none", "acodec": "opus", "tbr": 160, "url": "https://cdn/audio" }
            ]
        })";
        YoutubeVideoMetadata meta{};
        Check(ParseYtDlpInfoJson(ytdlpJson, meta) && meta.status == YoutubeResolveStatus::Ok, "yt-dlp JSON parsed");
        meta.subtitles = cues;

        // Negative DRM check
        YoutubeVideoMetadata drmMeta{};
        const std::string drmJson = R"({"id":"drm12345678","title":"Pelicula DRM","duration":500,"formats":[{"format_id":"1","height":1080,"has_drm":true,"url":"https://drm"}]})";
        ParseYtDlpInfoJson(drmJson, drmMeta);
        Check(drmMeta.status == YoutubeResolveStatus::RequiresSystemBrowserDrm && !drmMeta.fallbackSystemBrowserUrl.empty(),
              "DRM-only video cleanly triggers system browser fallback");

        // 3. Full NativeYoutubeSession study workflow (0 WebView2, hot quality switch, A-B loop, frame capture, stroke anchor)
        NativeYoutubeSession sess;
        Check(!sess.UsesWebView() && sess.IdleGpuFramesWhilePaused() == 0u, "Zero WebView2 & 0 idle GPU frames guaranteed");
        Check(sess.OpenUrlOfflineCheck("https://youtu.be/abcDEF_1234", false) == YoutubeResolveStatus::OfflineOrNetworkError,
              "Offline negative test returns OfflineOrNetworkError");

        Check(sess.OpenFromMetadata(meta, 63000ULL) == YoutubeResolveStatus::Ok, "Loaded metadata into NativeYoutubeSession");
        Check(sess.ActiveSubtitleAt(63000ULL).find("flujo magnetico") != std::string::npos, "Active subtitle synced to 63 s");

        // Hot quality switch 360p -> 1080p -> Data Saver <= 480p -> Audio-only preserving exact timestamp!
        YoutubeQualityPolicy p360{}; p360.targetHeightPx = 360;
        Check(sess.SwitchQuality(p360) && sess.ActiveStream()->heightPx == 360 && sess.PositionMs() == 63000ULL,
              "Hot switch to 360p preserved exact 63000 ms position");

        YoutubeQualityPolicy p1080{}; p1080.targetHeightPx = 1080; p1080.prefer60Fps = true; p1080.codecPref = YoutubeCodecPreference::VP9;
        Check(sess.SwitchQuality(p1080) && sess.ActiveStream()->heightPx == 1080 && sess.PositionMs() == 63000ULL,
              "Hot switch to 1080p60 VP9 preserved exact 63000 ms position");

        YoutubeQualityPolicy pSaver{}; pSaver.targetHeightPx = 2160; pSaver.dataSaverActive = true; pSaver.dataSaverMaxHeightPx = 480;
        Check(sess.SwitchQuality(pSaver) && sess.ActiveStream()->heightPx <= 480, "Data saver capped resolution <= 480p");

        YoutubeQualityPolicy pAudio{}; pAudio.audioOnlyMode = true;
        Check(sess.SwitchQuality(pAudio) && sess.ActiveStream()->audioOnly, "Audio-only mode selected Opus audio stream");

        // A-B loop & speed control
        sess.SetPlaybackSpeed(1.5);
        sess.SetAbLoop(true, 10000ULL, 15000ULL);
        sess.SeekMs(14000ULL);
        sess.Play();
        sess.AdvanceClockMs(1000ULL); // +1500 ms -> crosses 15000 ms -> wraps modulo to 10500 ms!
        Check(sess.PositionMs() == 10500ULL, "A-B loop wrapped cleanly inside [A..B] (got " + std::to_string(sess.PositionMs()) + " ms)");

        // Transcript search
        const auto hits = sess.SearchTranscript("Lenz");
        Check(hits.size() == 1u && hits[0].startMs == 10000ULL, "Transcript search found 'Lenz' at 10 s");

        // Capture Frame -> DocumentModel with verified https://youtu.be/<id>?t=<sec> backlink
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        sess.SeekMs(95000ULL);
        RasterImageBgra32 frame{};
        frame.width = 32; frame.height = 18;
        frame.pixels.assign(32u * 18u * 4u, 200u);
        const std::uint64_t frameObjId = sess.CaptureFrameToDocument(doc, { false, 0 }, frame, { 60.0, 80.0, 320.0, 180.0 });
        Check(frameObjId != 0 && doc.Pages()[0].objects.size() == 1u, "Captured YouTube frame onto canvas");
        Check(doc.Pages()[0].objects[0].linkUrlUtf8 == "https://youtu.be/abcDEF_1234?t=95",
              "Captured frame carries exact timestamp backlink: " + doc.Pages()[0].objects[0].linkUrlUtf8);

        // Ink stroke timestamp anchor & fast seek < 250 ms
        AnnotationObject noteStroke{};
        noteStroke.kind = ObjectKind::InkStroke;
        sess.AttachVideoTimestampToStroke(noteStroke);
        sess.SeekMs(0ULL);
        const auto t0 = std::chrono::steady_clock::now();
        Check(sess.SeekFromAnchoredStroke(noteStroke) && sess.PositionMs() == 95000ULL, "Anchored stroke jumped video back to 95 s");
        const double seekMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        Check(seekMs < 250.0, "Stroke-to-video seek latency < 250 ms (got " + std::to_string(seekMs) + " ms)");

        // Live decoupled yt-dlp resolver negative & safety gates (offline deterministic)
        YoutubeVideoMetadata badMeta{};
        Check(ResolveLiveViaYtDlp("https://example.invalid/watch?v=not_youtube;calc.exe", badMeta) == YoutubeResolveStatus::InvalidUrl,
              "ResolveLiveViaYtDlp rejects non-YouTube / injected URL");
        YoutubeVideoMetadata missingBinMeta{};
        const auto missingSt = ResolveLiveViaYtDlp(
            "https://youtu.be/abcDEF_1234", missingBinMeta, "C:\\NonExistent\\yt-dlp-missing-9999.exe", 1500);
        Check(missingSt == YoutubeResolveStatus::ResolverUnavailable &&
              missingBinMeta.fallbackSystemBrowserUrl == "https://www.youtube.com/watch?v=abcDEF_1234",
              "ResolveLiveViaYtDlp returns clean ResolverUnavailable fallback when binary is absent");

        // 4. Real Windows Media Foundation MP4 decode + pause release + frame capture to DocumentModel
        const std::filesystem::path mp4Path =
            std::filesystem::temp_directory_path() / L"cuadernu_yt_mf_real_decode_test.mp4";
        std::error_code ec;
        std::filesystem::remove(mp4Path, ec);
        std::string mfErr;
        const bool wroteMp4 = WriteSyntheticTestVideoFile(mp4Path.wstring(), 160, 96, 15, 15, &mfErr);
        Check(wroteMp4, "WriteSyntheticTestVideoFile created real MP4 via Media Foundation: " + mfErr);
        if (wroteMp4) {
            NativeYoutubeSession mfSess;
            Check(mfSess.OpenMediaFoundationSource(mp4Path.wstring(), &mfErr),
                  "OpenMediaFoundationSource decoded real MP4 poster frame: " + mfErr);
            Check(!mfSess.IsPlaying() && mfSess.HasRealDecodedFrame(),
                  "Media Foundation session opens paused with real decoded BGRA frame");
            Check(mfSess.CurrentFrameBgra().width == 160 && mfSess.CurrentFrameBgra().height == 96,
                  "Decoded Media Foundation frame dimensions match 160x96 (got " +
                  std::to_string(mfSess.CurrentFrameBgra().width) + "x" +
                  std::to_string(mfSess.CurrentFrameBgra().height) + ")");
            mfSess.Play();
            mfSess.TickMediaDecode();
            mfSess.Pause();
            Check(!mfSess.IsPlaying() && mfSess.IdleGpuFramesWhilePaused() == 0u,
                  "Pause releases Media Foundation decoder cleanly");

            DocumentModel mfDoc;
            mfDoc.ResetToBlank(DocumentMode::PaginatedPdf);
            const std::uint64_t realCapId = mfSess.CaptureFrameToDocument(
                mfDoc, { false, 0 }, mfSess.CurrentFrameBgra(), { 40.0, 40.0, 320.0, 180.0 });
            Check(realCapId != 0 && mfDoc.Pages()[0].objects.size() == 1u &&
                  mfDoc.Pages()[0].objects[0].imagePixelW == 160 &&
                  mfDoc.Pages()[0].objects[0].imagePixelH == 96 &&
                  !mfDoc.Pages()[0].objects[0].pngBytes.empty(),
                  "Real decoded Media Foundation frame captured into DocumentModel as PNG");
            std::filesystem::remove(mp4Path, ec);
        }
    }

    if (g_failures == 0) {
        std::cout << "[PASS] NativeYoutubeAndWsolaTest: all 3.16 & shared WSOLA 3.6 gates verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] NativeYoutubeAndWsolaTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
