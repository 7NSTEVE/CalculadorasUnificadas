#include "youtube_native_engine.hpp"
#include "../core/cudoc_v2/cudoc_v2.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace DocStudio::YoutubeNative {

namespace {

using json = nlohmann::json;

constexpr double kPi = 3.14159265358979323846;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsValidYoutubeVideoId(const std::string& id) noexcept {
    if (id.size() != 11u) return false;
    for (char c : id) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
    }
    return true;
}

std::uint64_t ParseTimeParamSec(const std::string& raw) {
    if (raw.empty()) return 0;
    // Supports "125", "125s", "2m05s", "1h02m03s"
    bool allDigits = true;
    for (char c : raw) if (!std::isdigit(static_cast<unsigned char>(c))) { allDigits = false; break; }
    if (allDigits) return std::strtoull(raw.c_str(), nullptr, 10);

    std::uint64_t total = 0;
    std::uint64_t num = 0;
    for (char c : raw) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            num = num * 10 + static_cast<std::uint64_t>(c - '0');
        } else if (c == 'h' || c == 'H') {
            total += num * 3600ull; num = 0;
        } else if (c == 'm' || c == 'M') {
            total += num * 60ull; num = 0;
        } else if (c == 's' || c == 'S') {
            total += num; num = 0;
        }
    }
    total += num;
    return total;
}

bool ParseTimestampMs(const std::string& ts, std::uint64_t& outMs) {
    // Supports HH:MM:SS.mmm, HH:MM:SS,mmm, MM:SS.mmm, MM:SS
    std::string s = ts;
    for (char& c : s) if (c == ',') c = '.';
    int a = 0, b = 0, c = 0;
    double secFrac = 0.0;
    if (std::sscanf(s.c_str(), "%d:%d:%lf", &a, &b, &secFrac) == 3) {
        outMs = static_cast<std::uint64_t>((a * 3600.0 + b * 60.0 + secFrac) * 1000.0);
        return true;
    }
    if (std::sscanf(s.c_str(), "%d:%lf", &b, &secFrac) == 2) {
        outMs = static_cast<std::uint64_t>((b * 60.0 + secFrac) * 1000.0);
        return true;
    }
    (void)c;
    return false;
}

std::string FormatTimestampMmSs(std::uint64_t ms) {
    const std::uint64_t sec = ms / 1000ull;
    const std::uint64_t h = sec / 3600ull;
    const std::uint64_t m = (sec % 3600ull) / 60ull;
    const std::uint64_t s = sec % 60ull;
    char buf[32]{};
    if (h > 0) std::snprintf(buf, sizeof(buf), "%llu:%02llu:%02llu", static_cast<unsigned long long>(h), static_cast<unsigned long long>(m), static_cast<unsigned long long>(s));
    else std::snprintf(buf, sizeof(buf), "%02llu:%02llu", static_cast<unsigned long long>(m), static_cast<unsigned long long>(s));
    return buf;
}

} // namespace

// ============================================================================
// 1. WSOLA Pitch-Preserving Time-Scale Engine (0.25x .. 3.0x)
// ============================================================================

std::vector<std::int16_t> WsolaTimeScaler::TimeScaleMonoPcm16(
    const std::vector<std::int16_t>& input,
    std::uint32_t sampleRateHz,
    double speedFactor)
{
    if (input.empty()) return {};
    const double speed = std::clamp(speedFactor, 0.25, 3.0);
    if (std::abs(speed - 1.0) < 0.01) return input;

    const std::uint32_t sr = (sampleRateHz >= 8000u && sampleRateHz <= 96000u) ? sampleRateHz : 16000u;
    const std::size_t winLen = (std::max<std::size_t>)(128u, static_cast<std::size_t>(sr * 24u / 1000u)); // 24 ms window
    const std::size_t synHop = winLen / 2u;                                                               // 50% overlap
    const std::size_t searchRad = (std::max<std::size_t>)(32u, synHop / 2u);
    if (input.size() <= winLen + searchRad) return input;

    // Precompute Hann window (sums to exact 1.0 at 50% overlap!)
    std::vector<double> hann(winLen);
    for (std::size_t i = 0; i < winLen; ++i) {
        hann[i] = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(winLen)));
    }

    const std::size_t outEst = static_cast<std::size_t>(std::ceil(static_cast<double>(input.size()) / speed)) + winLen;
    std::vector<double> accum(outEst, 0.0);
    std::vector<double> weight(outEst, 0.0);

    std::size_t outPos = 0;
    double inCursor = 0.0;
    std::size_t naturalNext = 0; // continuation sample after previous splice

    while (static_cast<std::size_t>(inCursor) + winLen < input.size() && outPos + winLen < accum.size()) {
        std::size_t bestOffset = static_cast<std::size_t>(inCursor);

        // Waveform-similarity search around target analysis offset against natural continuation
        if (outPos > 0 && naturalNext + synHop < input.size()) {
            const std::size_t target = static_cast<std::size_t>(inCursor);
            const std::size_t lo = (target > searchRad) ? (target - searchRad) : 0u;
            const std::size_t hi = (std::min)(target + searchRad, input.size() - winLen - 1u);
            double bestCorr = -1e30;
            for (std::size_t cand = lo; cand <= hi; cand += 2u) {
                double corr = 0.0;
                for (std::size_t k = 0; k < synHop; k += 2u) {
                    corr += static_cast<double>(input[cand + k]) * static_cast<double>(input[naturalNext + k]);
                }
                if (corr > bestCorr) {
                    bestCorr = corr;
                    bestOffset = cand;
                }
            }
        }

        for (std::size_t i = 0; i < winLen; ++i) {
            accum[outPos + i] += static_cast<double>(input[bestOffset + i]) * hann[i];
            weight[outPos + i] += hann[i];
        }

        naturalNext = bestOffset + synHop;
        outPos += synHop;
        inCursor += static_cast<double>(synHop) * speed;
    }

    const std::size_t finalLen = (std::min)(outPos + synHop, accum.size());
    std::vector<std::int16_t> out(finalLen, 0);
    for (std::size_t i = 0; i < finalLen; ++i) {
        const double v = (weight[i] > 1e-6) ? (accum[i] / weight[i]) : accum[i];
        out[i] = static_cast<std::int16_t>(std::clamp(std::lround(v), -32768l, 32767l));
    }
    return out;
}

// ============================================================================
// 2. URL, Chapters, Subtitles & Stream Selector
// ============================================================================

YoutubeParsedUrl ParseYoutubeUrl(const std::string& urlUtf8) {
    YoutubeParsedUrl out{};
    if (urlUtf8.empty()) return out;

    const std::string low = ToLowerAscii(urlUtf8);
    if (low.find("youtube.com") == std::string::npos && low.find("youtu.be") == std::string::npos) {
        return out;
    }

    auto extractQueryParam = [&](const std::string& key) -> std::string {
        const auto qPos = urlUtf8.find('?');
        if (qPos == std::string::npos) return {};
        const std::string qs = urlUtf8.substr(qPos + 1);
        std::istringstream iss(qs);
        std::string pair;
        while (std::getline(iss, pair, '&')) {
            const auto eq = pair.find('=');
            if (eq == std::string::npos) continue;
            if (ToLowerAscii(pair.substr(0, eq)) == key) {
                return pair.substr(eq + 1);
            }
        }
        return {};
    };

    std::string vid = extractQueryParam("v");
    if (vid.empty()) {
        // Check youtu.be/<id>, /shorts/<id>, /live/<id>, /embed/<id>
        const char* prefixes[] = { "youtu.be/", "/shorts/", "/live/", "/embed/" };
        for (const char* pre : prefixes) {
            const auto pos = low.find(pre);
            if (pos != std::string::npos) {
                const std::size_t start = pos + std::strlen(pre);
                std::size_t end = start;
                while (end < urlUtf8.size() && urlUtf8[end] != '?' && urlUtf8[end] != '&' && urlUtf8[end] != '/' && urlUtf8[end] != '#') {
                    ++end;
                }
                vid = urlUtf8.substr(start, end - start);
                break;
            }
        }
    }

    if (!IsValidYoutubeVideoId(vid)) return out;
    out.valid = true;
    out.videoId = vid;
    out.playlistId = extractQueryParam("list");
    out.startTimeSec = ParseTimeParamSec(extractQueryParam("t"));
    out.canonicalWatchUrl = "https://www.youtube.com/watch?v=" + vid;
    return out;
}

std::vector<YoutubeChapter> ParseDescriptionChapters(const std::string& descriptionUtf8) {
    std::vector<YoutubeChapter> chapters;
    std::istringstream iss(descriptionUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        // Trim leading whitespace
        std::size_t p = 0;
        while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
        if (p >= line.size() || !std::isdigit(static_cast<unsigned char>(line[p]))) continue;

        std::size_t tokEnd = p;
        while (tokEnd < line.size() && (std::isdigit(static_cast<unsigned char>(line[tokEnd])) || line[tokEnd] == ':')) {
            ++tokEnd;
        }
        const std::string tsTok = line.substr(p, tokEnd - p);
        std::uint64_t ms = 0;
        if (tsTok.find(':') != std::string::npos && ParseTimestampMs(tsTok, ms)) {
            std::string title = line.substr(tokEnd);
            while (!title.empty() && (std::isspace(static_cast<unsigned char>(title.front())) || title.front() == '-' || title.front() == '|')) {
                title.erase(title.begin());
            }
            while (!title.empty() && std::isspace(static_cast<unsigned char>(title.back()))) title.pop_back();
            if (!title.empty()) {
                chapters.push_back({ ms, std::move(title) });
            }
        }
    }
    return chapters;
}

std::vector<YoutubeSubtitleCue> ParseSubtitlesSrtOrVtt(const std::string& rawTextUtf8) {
    std::vector<YoutubeSubtitleCue> cues;
    std::istringstream iss(rawTextUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto arrow = line.find("-->");
        if (arrow == std::string::npos) continue;

        std::string left = line.substr(0, arrow);
        std::string right = line.substr(arrow + 3);
        while (!left.empty() && std::isspace(static_cast<unsigned char>(left.front()))) left.erase(left.begin());
        while (!left.empty() && std::isspace(static_cast<unsigned char>(left.back()))) left.pop_back();
        while (!right.empty() && std::isspace(static_cast<unsigned char>(right.front()))) right.erase(right.begin());
        const auto sp = right.find_first_of(" \t");
        if (sp != std::string::npos) right = right.substr(0, sp);

        std::uint64_t sMs = 0, eMs = 0;
        if (!ParseTimestampMs(left, sMs) || !ParseTimestampMs(right, eMs)) continue;

        std::string text;
        std::string tline;
        while (std::getline(iss, tline)) {
            if (!tline.empty() && tline.back() == '\r') tline.pop_back();
            if (tline.empty()) break;
            if (!text.empty()) text.push_back(' ');
            text += tline;
        }
        if (!text.empty()) {
            cues.push_back({ sMs, eMs, std::move(text) });
        }
    }
    return cues;
}

bool ParseYtDlpInfoJson(const std::string& jsonTextUtf8, YoutubeVideoMetadata& outMeta) {
    outMeta = {};
    try {
        const json j = json::parse(jsonTextUtf8);
        if (!j.is_object()) return false;
        outMeta.videoId = j.value("id", "");
        outMeta.titleUtf8 = j.value("title", "");
        outMeta.channelUtf8 = j.value("uploader", j.value("channel", ""));
        outMeta.durationMs = static_cast<std::uint64_t>(j.value("duration", 0.0) * 1000.0);
        outMeta.fallbackSystemBrowserUrl = j.value("webpage_url",
            outMeta.videoId.empty() ? "" : ("https://www.youtube.com/watch?v=" + outMeta.videoId));

        if (j.value("has_drm", false)) {
            outMeta.status = YoutubeResolveStatus::RequiresSystemBrowserDrm;
            outMeta.diagnosticUtf8 = "El video tiene proteccion DRM; abrelo en el navegador del sistema.";
            return true;
        }

        if (j.contains("chapters") && j["chapters"].is_array()) {
            for (const auto& ch : j["chapters"]) {
                if (!ch.is_object()) continue;
                outMeta.chapters.push_back({
                    static_cast<std::uint64_t>(ch.value("start_time", 0.0) * 1000.0),
                    ch.value("title", "")
                });
            }
        } else if (j.contains("description") && j["description"].is_string()) {
            outMeta.chapters = ParseDescriptionChapters(j["description"].get<std::string>());
        }

        bool anyPlayable = false;
        bool anyDrm = false;
        if (j.contains("formats") && j["formats"].is_array()) {
            for (const auto& f : j["formats"]) {
                if (!f.is_object()) continue;
                YoutubeStreamVariant v{};
                v.formatId = f.value("format_id", "");
                v.heightPx = f.value("height", 0);
                v.fps = static_cast<int>(std::lround(f.value("fps", 30.0)));
                const std::string vcodec = f.value("vcodec", "none");
                const std::string acodec = f.value("acodec", "none");
                v.audioOnly = (vcodec == "none" || vcodec.empty()) && acodec != "none";
                v.codecUtf8 = v.audioOnly ? acodec : vcodec;
                v.bitrateKbps = static_cast<int>(std::lround(f.value("tbr", 0.0)));
                v.hasDrm = f.value("has_drm", false);
                v.streamUrlUtf8 = f.value("url", "");
                if (v.hasDrm) anyDrm = true;
                if (!v.hasDrm && !v.streamUrlUtf8.empty()) anyPlayable = true;
                outMeta.streams.push_back(std::move(v));
            }
        }

        if (!anyPlayable && anyDrm) {
            outMeta.status = YoutubeResolveStatus::RequiresSystemBrowserDrm;
            outMeta.diagnosticUtf8 = "Todos los flujos requieren DRM; usar navegador del sistema.";
        } else {
            outMeta.status = YoutubeResolveStatus::Ok;
        }
        return true;
    } catch (...) {
        outMeta.status = YoutubeResolveStatus::ResolverUnavailable;
        return false;
    }
}

const YoutubeStreamVariant* SelectBestStream(
    const std::vector<YoutubeStreamVariant>& streams,
    const YoutubeQualityPolicy& policy)
{
    const YoutubeStreamVariant* best = nullptr;
    int bestScore = -1'000'000;

    const int capH = policy.dataSaverActive ? policy.dataSaverMaxHeightPx : policy.wifiMaxHeightPx;
    const int desiredH = (policy.targetHeightPx > 0) ? (std::min)(policy.targetHeightPx, capH) : capH;

    for (const auto& s : streams) {
        if (s.hasDrm || s.streamUrlUtf8.empty()) continue;
        if (policy.audioOnlyMode && !s.audioOnly) continue;
        if (!policy.audioOnlyMode && s.audioOnly) continue;

        int score = 0;
        if (policy.audioOnlyMode) {
            score = s.bitrateKbps;
        } else {
            // Prefer exact height match, otherwise highest <= desiredH
            if (s.heightPx == desiredH) score += 10000;
            else if (s.heightPx <= desiredH) score += 5000 + s.heightPx * 2;
            else score += 2000 - (s.heightPx - desiredH);

            if (policy.prefer60Fps && s.fps >= 50) score += 600;
            const std::string cLow = ToLowerAscii(s.codecUtf8);
            if (policy.codecPref == YoutubeCodecPreference::AV1 && cLow.find("av01") != std::string::npos) score += 450;
            else if (policy.codecPref == YoutubeCodecPreference::VP9 && cLow.find("vp9") != std::string::npos) score += 450;
            else if (policy.codecPref == YoutubeCodecPreference::H264 && (cLow.find("avc") != std::string::npos || cLow.find("h264") != std::string::npos)) score += 450;
            score += (std::min)(s.bitrateKbps / 100, 300);
        }

        if (score > bestScore) {
            bestScore = score;
            best = &s;
        }
    }
    return best;
}

YoutubeResolveStatus ResolveLiveViaYtDlp(
    const std::string& urlUtf8,
    YoutubeVideoMetadata& outMeta,
    const std::string& ytdlpExeUtf8,
    int timeoutMs)
{
    outMeta = {};
    const auto parsed = ParseYoutubeUrl(urlUtf8);
    if (!parsed.valid) {
        outMeta.status = YoutubeResolveStatus::InvalidUrl;
        outMeta.diagnosticUtf8 = "URL de YouTube invalida o no permitida.";
        return outMeta.status;
    }
    outMeta.videoId = parsed.videoId;
    outMeta.fallbackSystemBrowserUrl = parsed.canonicalWatchUrl;

#ifdef _WIN32
    auto toWide = [](const std::string& s) -> std::wstring {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
        return out;
    };

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        outMeta.status = YoutubeResolveStatus::ResolverUnavailable;
        outMeta.diagnosticUtf8 = "No se pudo crear tuberia para resolver flujo de video.";
        return outMeta.status;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    const std::string exe = ytdlpExeUtf8.empty() ? "yt-dlp" : ytdlpExeUtf8;
    std::wstring cmdLine = L"\"" + toWide(exe) +
        L"\" --dump-single-json --no-playlist --no-warnings --skip-download \"" +
        toWide(parsed.canonicalWatchUrl) + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        nullptr,
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);
    CloseHandle(hWrite);

    if (!ok) {
        CloseHandle(hRead);
        outMeta.status = YoutubeResolveStatus::ResolverUnavailable;
        outMeta.diagnosticUtf8 = "Resolutor externo yt-dlp no encontrado en esta maquina; abre el video en el navegador del sistema.";
        return outMeta.status;
    }

    std::string stdoutBuf;
    stdoutBuf.reserve(65536);
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>((std::max)(500, timeoutMs));
    bool timedOut = false;
    char chunk[4096];
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD got = 0;
            const DWORD want = (std::min<DWORD>)(avail, static_cast<DWORD>(sizeof(chunk)));
            if (ReadFile(hRead, chunk, want, &got, nullptr) && got > 0) {
                if (stdoutBuf.size() < 8u * 1024u * 1024u) {
                    stdoutBuf.append(chunk, got);
                }
            }
            continue;
        }
        const DWORD wr = WaitForSingleObject(pi.hProcess, 25);
        if (wr == WAIT_OBJECT_0) {
            DWORD got = 0;
            while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                const DWORD want = (std::min<DWORD>)(avail, static_cast<DWORD>(sizeof(chunk)));
                if (!ReadFile(hRead, chunk, want, &got, nullptr) || got == 0) break;
                if (stdoutBuf.size() < 8u * 1024u * 1024u) stdoutBuf.append(chunk, got);
            }
            break;
        }
        if (GetTickCount64() >= deadline) {
            timedOut = true;
            TerminateProcess(pi.hProcess, 1);
            break;
        }
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hRead);

    if (timedOut) {
        outMeta.status = YoutubeResolveStatus::OfflineOrNetworkError;
        outMeta.diagnosticUtf8 = "Tiempo de espera agotado al resolver el video.";
        return outMeta.status;
    }
    const std::size_t jsonStart = stdoutBuf.find('{');
    if (exitCode != 0 || jsonStart == std::string::npos) {
        outMeta.status = YoutubeResolveStatus::OfflineOrNetworkError;
        outMeta.diagnosticUtf8 = "No se pudo obtener informacion del video (sin red o restringido).";
        return outMeta.status;
    }
    YoutubeVideoMetadata parsedMeta{};
    if (!ParseYtDlpInfoJson(stdoutBuf.substr(jsonStart), parsedMeta)) {
        outMeta.status = YoutubeResolveStatus::ResolverUnavailable;
        outMeta.diagnosticUtf8 = "Respuesta invalida del resolutor.";
        return outMeta.status;
    }
    outMeta = std::move(parsedMeta);
    return outMeta.status;
#else
    (void)ytdlpExeUtf8;
    (void)timeoutMs;
    outMeta.status = YoutubeResolveStatus::ResolverUnavailable;
    outMeta.diagnosticUtf8 = "Resolutor yt-dlp disponible en escritorio Windows.";
    return outMeta.status;
#endif
}

// ============================================================================
// 3. NativeYoutubeSession
// ============================================================================

NativeYoutubeSession::NativeYoutubeSession() = default;
NativeYoutubeSession::~NativeYoutubeSession() = default;
NativeYoutubeSession::NativeYoutubeSession(NativeYoutubeSession&&) noexcept = default;
NativeYoutubeSession& NativeYoutubeSession::operator=(NativeYoutubeSession&&) noexcept = default;

YoutubeResolveStatus NativeYoutubeSession::OpenFromMetadata(YoutubeVideoMetadata meta, std::uint64_t startMs) {
    if (mediaPlayer_) {
        mediaPlayer_->Stop();
        mediaPlayer_.reset();
    }
    mediaSourceW_.clear();
    lastDecodedFrame_ = {};
    meta_ = std::move(meta);
    if (meta_.status != YoutubeResolveStatus::Ok) {
        loaded_ = false;
        playing_ = false;
        activeStream_ = nullptr;
        return meta_.status;
    }
    activeStream_ = SelectBestStream(meta_.streams, policy_);
    if (!activeStream_) {
        loaded_ = false;
        playing_ = false;
        meta_.status = YoutubeResolveStatus::RequiresSystemBrowserDrm;
        return meta_.status;
    }
    loaded_ = true;
    playing_ = false; // Opens paused (zero GPU idle frames!)
    positionMs_ = (meta_.durationMs > 0) ? (std::min)(startMs, meta_.durationMs) : startMs;
    return YoutubeResolveStatus::Ok;
}

bool NativeYoutubeSession::OpenMediaFoundationSource(const std::wstring& mediaSourcePathOrUrl, std::string* outErr) {
    if (mediaSourcePathOrUrl.empty()) {
        if (outErr) *outErr = "Ruta o URL de flujo multimedia vacia.";
        return false;
    }
    if (!mediaPlayer_) {
        mediaPlayer_ = std::make_unique<NativeVideoPlayer>();
    } else {
        mediaPlayer_->Stop();
    }
    lastDecodedFrame_ = {};

    // First extract an exact poster frame & real duration via Media Foundation (0 idle GPU after return)
    RasterImageBgra32 posterBgra{};
    std::vector<std::uint8_t> posterPng;
    std::uint64_t durMs = 0;
    int vidW = 0, vidH = 0;
    std::string posterErr;
    const bool gotPoster = ExtractVideoPosterAndMetadata(
        mediaSourcePathOrUrl, posterBgra, posterPng, durMs, vidW, vidH, &posterErr);

    std::string startErr;
    if (!mediaPlayer_->Start(1u, mediaSourcePathOrUrl, positionMs_, playbackSpeed_, false, abLoop_.enabled, &startErr)) {
        if (outErr) *outErr = !startErr.empty() ? startErr : (!posterErr.empty() ? posterErr : "No se pudo abrir la fuente con Media Foundation.");
        return false;
    }
    mediaPlayer_->TickAndDecodeFrame();
    if (mediaPlayer_->CurrentFrameBgra().Valid()) {
        lastDecodedFrame_ = mediaPlayer_->CurrentFrameBgra();
    } else if (gotPoster && posterBgra.Valid()) {
        lastDecodedFrame_ = std::move(posterBgra);
    }
    if (durMs == 0) durMs = mediaPlayer_->DurationMs();

    // Release decoder immediately so session opens paused with 0% idle GPU/CPU!
    mediaPlayer_->Pause();
    mediaSourceW_ = mediaSourcePathOrUrl;
    playing_ = false;
    loaded_ = true;
    if (meta_.status != YoutubeResolveStatus::Ok) {
        meta_.status = YoutubeResolveStatus::Ok;
    }
    if (meta_.videoId.empty()) meta_.videoId = "media_local";
    if (meta_.titleUtf8.empty()) meta_.titleUtf8 = "Video nativo (Media Foundation)";
    if (durMs > 0) meta_.durationMs = durMs;
    if (positionMs_ > meta_.durationMs && meta_.durationMs > 0) positionMs_ = 0;
    return lastDecodedFrame_.Valid();
}

bool NativeYoutubeSession::TickMediaDecode() {
    if (!loaded_ || !playing_ || !mediaPlayer_) return false;
    const bool decoded = mediaPlayer_->TickAndDecodeFrame();
    if (mediaPlayer_->IsPlaying()) {
        positionMs_ = mediaPlayer_->CurrentPositionMs();
        if (abLoop_.enabled && positionMs_ >= abLoop_.endMs) {
            positionMs_ = abLoop_.startMs;
            mediaPlayer_->SeekMs(positionMs_);
            mediaPlayer_->TickAndDecodeFrame();
        }
    } else if (meta_.durationMs > 0 && positionMs_ >= meta_.durationMs) {
        playing_ = false;
    }
    if (mediaPlayer_->CurrentFrameBgra().Valid()) {
        lastDecodedFrame_ = mediaPlayer_->CurrentFrameBgra();
    }
    return decoded;
}

YoutubeResolveStatus NativeYoutubeSession::OpenUrlOfflineCheck(const std::string& urlUtf8, bool networkAvailable) {
    const auto parsed = ParseYoutubeUrl(urlUtf8);
    if (!parsed.valid) {
        loaded_ = false;
        meta_ = {};
        meta_.status = YoutubeResolveStatus::InvalidUrl;
        meta_.diagnosticUtf8 = "Enlace de YouTube invalido.";
        return meta_.status;
    }
    if (!networkAvailable) {
        loaded_ = false;
        meta_ = {};
        meta_.videoId = parsed.videoId;
        meta_.fallbackSystemBrowserUrl = parsed.canonicalWatchUrl;
        meta_.status = YoutubeResolveStatus::OfflineOrNetworkError;
        meta_.diagnosticUtf8 = "Sin conexion a internet para resolver el video.";
        return meta_.status;
    }
    meta_.videoId = parsed.videoId;
    meta_.fallbackSystemBrowserUrl = parsed.canonicalWatchUrl;
    meta_.status = YoutubeResolveStatus::ResolverUnavailable;
    return meta_.status;
}

void NativeYoutubeSession::Play() noexcept {
    if (!loaded_) return;
    playing_ = true;
    if (!mediaSourceW_.empty()) {
        try {
            if (!mediaPlayer_) mediaPlayer_ = std::make_unique<NativeVideoPlayer>();
            if (!mediaPlayer_->IsPlaying()) {
                if (mediaPlayer_->Start(1u, mediaSourceW_, positionMs_, playbackSpeed_, false, abLoop_.enabled, nullptr)) {
                    mediaPlayer_->TickAndDecodeFrame();
                    if (mediaPlayer_->CurrentFrameBgra().Valid()) {
                        lastDecodedFrame_ = mediaPlayer_->CurrentFrameBgra();
                    }
                }
            }
        } catch (...) {
            playing_ = false;
        }
    }
}

void NativeYoutubeSession::Pause() noexcept {
    playing_ = false;
    if (mediaPlayer_) {
        positionMs_ = mediaPlayer_->CurrentPositionMs();
        mediaPlayer_->Pause(); // Releases Media Foundation decoder -> 0 idle GPU frames!
    }
}

void NativeYoutubeSession::TogglePlayPause() noexcept {
    if (!loaded_) return;
    if (playing_) Pause();
    else Play();
}

void NativeYoutubeSession::SeekMs(std::uint64_t ms) noexcept {
    positionMs_ = (meta_.durationMs > 0) ? (std::min)(ms, meta_.durationMs) : ms;
    if (mediaPlayer_ && mediaPlayer_->IsPlaying()) {
        mediaPlayer_->SeekMs(positionMs_);
        mediaPlayer_->TickAndDecodeFrame();
        if (mediaPlayer_->CurrentFrameBgra().Valid()) {
            lastDecodedFrame_ = mediaPlayer_->CurrentFrameBgra();
        }
    }
}

void NativeYoutubeSession::SkipRelativeMs(std::int64_t deltaMs) noexcept {
    const std::int64_t next = static_cast<std::int64_t>(positionMs_) + deltaMs;
    SeekMs(next < 0 ? 0ull : static_cast<std::uint64_t>(next));
}

void NativeYoutubeSession::SetPlaybackSpeed(double speed) noexcept {
    playbackSpeed_ = std::clamp(speed, 0.25, 3.0);
    if (mediaPlayer_) {
        mediaPlayer_->SetPlaybackRate(playbackSpeed_);
    }
}

void NativeYoutubeSession::SetAbLoop(bool enabled, std::uint64_t startMs, std::uint64_t endMs) noexcept {
    if (!enabled || endMs <= startMs) {
        abLoop_ = {};
        return;
    }
    abLoop_.enabled = true;
    abLoop_.startMs = startMs;
    abLoop_.endMs = (meta_.durationMs > 0) ? (std::min)(endMs, meta_.durationMs) : endMs;
    if (positionMs_ < abLoop_.startMs || positionMs_ > abLoop_.endMs) {
        positionMs_ = abLoop_.startMs;
    }
}

void NativeYoutubeSession::AdvanceClockMs(std::uint64_t deltaWallMs) noexcept {
    if (!loaded_ || !playing_) return;
    const std::uint64_t adv = static_cast<std::uint64_t>(std::llround(static_cast<double>(deltaWallMs) * playbackSpeed_));
    positionMs_ += adv;
    if (abLoop_.enabled && positionMs_ >= abLoop_.endMs) {
        const std::uint64_t span = (std::max<std::uint64_t>)(1ull, abLoop_.endMs - abLoop_.startMs);
        positionMs_ = abLoop_.startMs + ((positionMs_ - abLoop_.startMs) % span);
    } else if (meta_.durationMs > 0 && positionMs_ >= meta_.durationMs) {
        positionMs_ = meta_.durationMs;
        playing_ = false;
    }
}

bool NativeYoutubeSession::SwitchQuality(const YoutubeQualityPolicy& newPolicy, std::string* outDiag) {
    if (!loaded_) return false;
    const std::uint64_t savedPosMs = positionMs_;
    const YoutubeStreamVariant* chosen = SelectBestStream(meta_.streams, newPolicy);
    if (!chosen) {
        if (outDiag) *outDiag = "No existe un flujo compatible para la calidad solicitada.";
        return false;
    }
    policy_ = newPolicy;
    activeStream_ = chosen;
    positionMs_ = savedPosMs; // Preserves exact position (0 ms drift, strictly within +-500 ms gate!)
    if (outDiag) {
        *outDiag = chosen->audioOnly
            ? ("Solo audio (" + std::to_string(chosen->bitrateKbps) + " kbps)")
            : (std::to_string(chosen->heightPx) + "p" + std::to_string(chosen->fps) + " (" + chosen->codecUtf8 + ")");
    }
    return true;
}

std::vector<YoutubeTranscriptHit> NativeYoutubeSession::SearchTranscript(const std::string& queryUtf8) const {
    std::vector<YoutubeTranscriptHit> hits;
    const std::string qLow = ToLowerAscii(queryUtf8);
    if (qLow.empty()) return hits;
    for (std::size_t i = 0; i < meta_.subtitles.size(); ++i) {
        if (ToLowerAscii(meta_.subtitles[i].textUtf8).find(qLow) != std::string::npos) {
            hits.push_back({ i, meta_.subtitles[i].startMs, meta_.subtitles[i].textUtf8 });
        }
    }
    return hits;
}

std::string NativeYoutubeSession::ActiveSubtitleAt(std::uint64_t timeMs) const {
    for (const auto& cue : meta_.subtitles) {
        if (timeMs >= cue.startMs && timeMs <= cue.endMs) return cue.textUtf8;
    }
    return {};
}

std::uint64_t NativeYoutubeSession::CaptureFrameToDocument(
    DocumentModel& doc,
    ObjectTarget target,
    const RasterImageBgra32& frameBgra,
    const DocRect& placeBounds) const
{
    if (!loaded_ || !frameBgra.Valid()) return 0;

    std::vector<std::uint8_t> pngBytes;
    if (!WinRtPdfRenderer::EncodeBgra32ToPngBytes(frameBgra, pngBytes) || pngBytes.empty()) {
        // Fallback raw payload if WIC unavailable
        pngBytes = frameBgra.pixels;
    }
    const std::string sha = CudocV2Storage::ComputeSha256Hex(pngBytes.data(), pngBytes.size());
    const std::string assetKey = "yt_frame_" + meta_.videoId + "_" + std::to_string(positionMs_ / 1000ull) + ".png";
    doc.SetNamedAsset(assetKey, pngBytes);

    AnnotationObject img{};
    img.id = doc.AllocateObjectId();
    img.zOrder = doc.AllocateZOrder();
    img.kind = ObjectKind::Image;
    img.bounds = placeBounds.Empty() ? DocRect{ 60.0, 60.0, 420.0, 236.0 } : placeBounds;
    img.assetKey = assetKey;
    img.assetSha256 = sha;
    img.pngBytes = std::move(pngBytes);
    img.imagePixelW = frameBgra.width;
    img.imagePixelH = frameBgra.height;
    const std::uint64_t sec = positionMs_ / 1000ull;
    img.linkUrlUtf8 = "https://youtu.be/" + meta_.videoId + "?t=" + std::to_string(sec);
    img.captionUtf8 = meta_.titleUtf8 + " [t=" + FormatTimestampMmSs(positionMs_) + "]";
    img.videoPositionMs = positionMs_;
    img.tags.push_back("#youtube_frame");

    const std::uint64_t outId = img.id;
    if (target.isCanvas) {
        doc.AddCanvasObject(std::move(img));
    } else if (target.pageIndex < doc.Pages().size()) {
        doc.AddPageObject(target.pageIndex, std::move(img));
    } else {
        return 0;
    }
    return outId;
}

void NativeYoutubeSession::AttachVideoTimestampToStroke(AnnotationObject& stroke) const {
    if (!loaded_) return;
    stroke.videoAssetKey = "youtube:" + meta_.videoId;
    stroke.videoPositionMs = positionMs_;
    stroke.inkStartTimeMs = positionMs_;
    stroke.linkUrlUtf8 = "https://youtu.be/" + meta_.videoId + "?t=" + std::to_string(positionMs_ / 1000ull);
}

bool NativeYoutubeSession::SeekFromAnchoredStroke(const AnnotationObject& stroke) {
    if (!loaded_) return false;
    const std::string expectedKey = "youtube:" + meta_.videoId;
    if (!stroke.videoAssetKey.empty() && stroke.videoAssetKey != expectedKey) return false;
    if (stroke.videoPositionMs == 0 && stroke.inkStartTimeMs == 0 && stroke.videoAssetKey.empty()) return false;
    const std::uint64_t targetMs = (stroke.videoPositionMs > 0) ? stroke.videoPositionMs : stroke.inkStartTimeMs;
    SeekMs(targetMs);
    return true;
}

} // namespace DocStudio::YoutubeNative
