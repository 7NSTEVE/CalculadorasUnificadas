#include "audio_timeline.hpp"
#include "utf_conv.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <sapi.h>
#include <wrl/client.h>
#pragma comment(lib, "winmm.lib")
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace DocStudio {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

void PutU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void PutU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

std::uint32_t GetU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint16_t GetU16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}

} // namespace

AudioTimelineSession::~AudioTimelineSession() {
    StopAudioPlayback();
    if (asyncRecording_.load(std::memory_order_acquire)) {
        StopContinuousMicRecording();
    } else if (recThread_.joinable()) {
        recThread_.join();
    }
    if (playThread_.joinable()) {
        playThread_.join();
    }
}

bool AudioTimelineSession::EncodeWavPcm16(
    const std::vector<std::int16_t>& samples,
    std::uint32_t sampleRateHz,
    std::vector<std::uint8_t>& outWavBytes)
{
    if (sampleRateHz == 0) return false;
    const std::uint32_t dataSize = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint32_t riffSize = 36u + dataSize;
    outWavBytes.clear();
    outWavBytes.reserve(44u + dataSize);

    const char* riff = "RIFF";
    outWavBytes.insert(outWavBytes.end(), riff, riff + 4);
    PutU32(outWavBytes, riffSize);
    const char* wave = "WAVEfmt ";
    outWavBytes.insert(outWavBytes.end(), wave, wave + 8);
    PutU32(outWavBytes, 16u);                  // PCM fmt chunk size
    PutU16(outWavBytes, 1u);                   // audio format = 1 (PCM)
    PutU16(outWavBytes, 1u);                   // mono
    PutU32(outWavBytes, sampleRateHz);
    PutU32(outWavBytes, sampleRateHz * 2u);    // byte rate
    PutU16(outWavBytes, 2u);                   // block align
    PutU16(outWavBytes, 16u);                  // bits per sample
    const char* dataTag = "data";
    outWavBytes.insert(outWavBytes.end(), dataTag, dataTag + 4);
    PutU32(outWavBytes, dataSize);

    for (std::int16_t s : samples) {
        const std::uint16_t u = static_cast<std::uint16_t>(s);
        outWavBytes.push_back(static_cast<std::uint8_t>(u & 0xFFu));
        outWavBytes.push_back(static_cast<std::uint8_t>((u >> 8) & 0xFFu));
    }
    return true;
}

bool AudioTimelineSession::DecodeWavPcm16(
    const std::uint8_t* wavBytes,
    std::size_t size,
    std::vector<std::int16_t>& outSamples,
    std::uint32_t& outSampleRateHz)
{
    outSamples.clear();
    if (!wavBytes || size < 44) return false;
    if (std::memcmp(wavBytes, "RIFF", 4) != 0 || std::memcmp(wavBytes + 8, "WAVE", 4) != 0) return false;

    std::size_t pos = 12;
    bool haveFmt = false;
    bool haveData = false;
    std::uint16_t channels = 1;
    std::uint16_t bitsPerSample = 16;

    while (pos + 8 <= size) {
        const std::uint32_t chunkSize = GetU32(wavBytes + pos + 4);
        const std::size_t payloadPos = pos + 8;
        if (payloadPos + chunkSize > size) break;

        if (std::memcmp(wavBytes + pos, "fmt ", 4) == 0 && chunkSize >= 16) {
            const std::uint16_t fmt = GetU16(wavBytes + payloadPos);
            channels = GetU16(wavBytes + payloadPos + 2);
            outSampleRateHz = GetU32(wavBytes + payloadPos + 4);
            bitsPerSample = GetU16(wavBytes + payloadPos + 14);
            if (fmt != 1 || channels == 0 || bitsPerSample != 16 || outSampleRateHz == 0) return false;
            haveFmt = true;
        } else if (std::memcmp(wavBytes + pos, "data", 4) == 0) {
            if (!haveFmt) return false;
            const std::size_t frameCount = chunkSize / (static_cast<std::size_t>(channels) * 2u);
            outSamples.reserve(frameCount);
            for (std::size_t i = 0; i < frameCount; ++i) {
                const std::size_t base = payloadPos + i * static_cast<std::size_t>(channels) * 2u;
                outSamples.push_back(static_cast<std::int16_t>(GetU16(wavBytes + base)));
            }
            haveData = true;
            break;
        }
        pos = payloadPos + chunkSize + (chunkSize & 1u);
    }
    return haveFmt && haveData;
}

void AudioTimelineSession::StartRecording(std::uint32_t sampleRateHz) {
    StopAudioPlayback();
    std::lock_guard<std::mutex> lk(audioMutex_);
    sampleRateHz_ = (sampleRateHz == 0) ? 16000u : sampleRateHz;
    samples_.clear();
    cursorMs_ = 0;
    playing_ = false;
    paused_ = false;
    recording_ = true;
}

void AudioTimelineSession::AppendSamples(const std::int16_t* samples, std::size_t count) {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (!recording_ || paused_ || !samples || count == 0) return;
    samples_.insert(samples_.end(), samples, samples + count);
    cursorMs_ = (sampleRateHz_ == 0 || samples_.empty()) ? 0ull
        : (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
}

void AudioTimelineSession::AppendSyntheticTone(double freqHz, std::uint64_t durationMs, std::int16_t amplitude) {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (!recording_ || paused_ || durationMs == 0 || sampleRateHz_ == 0) return;
    const std::size_t n = static_cast<std::size_t>((durationMs * sampleRateHz_) / 1000ull);
    const std::size_t startIdx = samples_.size();
    samples_.reserve(startIdx + n);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(startIdx + i) / static_cast<double>(sampleRateHz_);
        const double val = std::sin(kTwoPi * freqHz * t) * static_cast<double>(amplitude);
        samples_.push_back(static_cast<std::int16_t>(std::clamp(val, -32767.0, 32767.0)));
    }
    cursorMs_ = (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
}

void AudioTimelineSession::StopRecording() {
    std::lock_guard<std::mutex> lk(audioMutex_);
    recording_ = false;
    paused_ = false;
    cursorMs_ = 0;
}

MicCaptureReport AudioTimelineSession::CaptureFromMicrophone(
    std::uint64_t durationMs,
    std::uint32_t sampleRateHz,
    bool simulateUnplug)
{
    MicCaptureReport rep;
    const std::uint64_t targetMs = std::clamp<std::uint64_t>(durationMs, 100ull, 30000ull);
    const std::uint32_t sr = (sampleRateHz == 0) ? 16000u : sampleRateHz;
    const std::size_t targetSamples = static_cast<std::size_t>((targetMs * sr) / 1000ull);

    StartRecording(sr);
    if (simulateUnplug || simulateNoCaptureDevice_) {
        // Honest hardware disconnect / missing mic handling: never synthesize fake 320 Hz sine waves (Rules 13 & 14)
        StopRecording();
        rep.hardwareUsed = false;
        rep.fallbackUsed = false;
        rep.unplugRecovered = simulateUnplug;
        rep.capturedMs = DurationMs();
        rep.deviceNameUtf8 = simulateUnplug ? "mic_unplugged_recovery" : "none";
        rep.statusNoteUtf8 = simulateUnplug
            ? "Desconexion de microfono gestionada; no se generaron muestras sinteticas."
            : "Sin dispositivo de captura de audio disponible.";
        return rep;
    }

#ifdef _WIN32
    const UINT numDevs = waveInGetNumDevs();
    if (numDevs > 0) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(0, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            int n = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                rep.deviceNameUtf8.resize(static_cast<std::size_t>(n - 1));
                WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, rep.deviceNameUtf8.data(), n - 1, nullptr, nullptr);
            }
        }
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 1;
        wfx.nSamplesPerSec = sr;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = 2;
        wfx.nAvgBytesPerSec = sr * 2u;

        HWAVEIN hWaveIn = nullptr;
        HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (hEvent && waveInOpen(&hWaveIn, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(hEvent), 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
            std::vector<std::int16_t> pcmBuf(targetSamples, 0);
            WAVEHDR hdr{};
            hdr.lpData = reinterpret_cast<LPSTR>(pcmBuf.data());
            hdr.dwBufferLength = static_cast<DWORD>(pcmBuf.size() * sizeof(std::int16_t));
            if (waveInPrepareHeader(hWaveIn, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                if (waveInAddBuffer(hWaveIn, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR &&
                    waveInStart(hWaveIn) == MMSYSERR_NOERROR) {
                    const DWORD waitMs = static_cast<DWORD>(targetMs + 600ull);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
                    while ((hdr.dwFlags & WHDR_DONE) == 0 && std::chrono::steady_clock::now() < deadline) {
                        WaitForSingleObject(hEvent, 80);
                    }
                    waveInStop(hWaveIn);
                    waveInReset(hWaveIn);
                    const std::size_t gotSamples = hdr.dwBytesRecorded / sizeof(std::int16_t);
                    if (gotSamples > 0) {
                        AppendSamples(pcmBuf.data(), (std::min)(gotSamples, pcmBuf.size()));
                        rep.hardwareUsed = true;
                        rep.statusNoteUtf8 = "Captured live PCM via WinMM waveIn";
                    }
                }
                waveInUnprepareHeader(hWaveIn, &hdr, sizeof(hdr));
            }
            waveInClose(hWaveIn);
        }
        if (hEvent) CloseHandle(hEvent);
    }
#else
    // POSIX / Linux: attempt bounded non-blocking ALSA arecord capture
    int pipefd[2]{ -1, -1 };
    if (::pipe(pipefd) == 0) {
        const pid_t pid = ::fork();
        if (pid == 0) {
            ::close(pipefd[0]);
            ::dup2(pipefd[1], STDOUT_FILENO);
            int devnull = ::open("/dev/null", O_WRONLY);
            if (devnull >= 0) { ::dup2(devnull, STDERR_FILENO); ::close(devnull); }
            ::close(pipefd[1]);
            const std::string srStr = std::to_string(sr);
            const std::string secStr = std::to_string((std::max<std::uint64_t>)(1ull, (targetMs + 999ull) / 1000ull));
            const char* argv[] = { "arecord", "-q", "-f", "S16_LE", "-r", srStr.c_str(), "-c", "1", "-t", "raw", "-d", secStr.c_str(), nullptr };
            ::execvp("arecord", const_cast<char* const*>(argv));
            ::_exit(127);
        } else if (pid > 0) {
            ::close(pipefd[1]);
            const int flags = ::fcntl(pipefd[0], F_GETFL, 0);
            ::fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
            std::vector<std::uint8_t> raw;
            const std::size_t wantBytes = targetSamples * sizeof(std::int16_t);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(targetMs + 500ull);
            while (raw.size() < wantBytes && std::chrono::steady_clock::now() < deadline) {
                struct pollfd pfd{ pipefd[0], POLLIN, 0 };
                const int pr = ::poll(&pfd, 1, 60);
                if (pr > 0 && (pfd.revents & POLLIN)) {
                    std::uint8_t buf[2048];
                    const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
                    if (n > 0) raw.insert(raw.end(), buf, buf + n);
                    else if (n == 0) break;
                } else if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
                    break;
                }
            }
            ::close(pipefd[0]);
            ::kill(pid, SIGTERM);
            int wstatus = 0;
            ::waitpid(pid, &wstatus, 0);
            if (raw.size() >= sizeof(std::int16_t) * (sr / 20u)) {
                const std::size_t got = (std::min)(targetSamples, raw.size() / sizeof(std::int16_t));
                std::vector<std::int16_t> pcm(got);
                std::memcpy(pcm.data(), raw.data(), got * sizeof(std::int16_t));
                AppendSamples(pcm.data(), pcm.size());
                rep.hardwareUsed = true;
                rep.deviceNameUtf8 = "alsa_default";
                rep.statusNoteUtf8 = "Captured live PCM via ALSA arecord";
            }
        } else {
            ::close(pipefd[0]);
            ::close(pipefd[1]);
        }
    }
#endif

    // Never synthesize fake 261.63 Hz tones when capture hardware is absent or unplugged (Rules 13 & 14)
    if (!rep.hardwareUsed) {
        rep.fallbackUsed = false;
        if (rep.deviceNameUtf8.empty()) rep.deviceNameUtf8 = "none";
        rep.statusNoteUtf8 = simulateUnplug
            ? "Captura interrumpida (desconexion simulada); se conservaron unicamente las muestras reales previas."
            : "Sin hardware de microfono activo; no se grabaron muestras sinteticas.";
    }

    StopRecording();
    rep.capturedMs = DurationMs();
    return rep;
}

bool AudioTimelineSession::StartContinuousMicRecording(std::uint32_t sampleRateHz, std::string* outStatusUtf8) {
    StopAudioPlayback();
    if (asyncRecording_.load(std::memory_order_acquire)) {
        if (outStatusUtf8) *outStatusUtf8 = "Grabaci\xC3\xB3n ya en curso.";
        return true;
    }
    if (recThread_.joinable()) recThread_.join();

    // Sin micrófono no se graba nada (revisión del 27-nov-2026): antes se grababa un tono
    // sintético de 261,6 Hz como si fuera audio de la clase.
    bool hasCaptureDevice = !simulateNoCaptureDevice_;
#ifdef _WIN32
    if (hasCaptureDevice && waveInGetNumDevs() == 0) hasCaptureDevice = false;
#else
    hasCaptureDevice = false; // la grabación continua solo existe en Windows (WinMM)
#endif
    if (!hasCaptureDevice) {
        if (outStatusUtf8) {
            *outStatusUtf8 = "No encontr\xC3\xA9 un micr\xC3\xB3" "fono. Conecta uno o revisa Configuraci\xC3\xB3n > Privacidad > Micr\xC3\xB3" "fono.";
        }
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        sampleRateHz_ = (sampleRateHz == 0) ? 16000u : sampleRateHz;
        samples_.clear();
        cursorMs_ = 0;
        playing_ = false;
        paused_ = false;
        recording_ = true;
        recDeviceNameUtf8_.clear();
    }
    stopRecRequested_.store(false, std::memory_order_release);
    recHardwareUsed_.store(false, std::memory_order_release);
    asyncRecording_.store(true, std::memory_order_release);

    const std::uint32_t sr = sampleRateHz_;
    recThread_ = std::thread([this, sr]() {
        const auto recStartTp = std::chrono::steady_clock::now();
        bool attemptedHw = false;
        bool gotAnyHwSample = false;
#ifdef _WIN32
        const UINT numDevs = waveInGetNumDevs();
        if (numDevs > 0) {
            WAVEINCAPSW caps{};
            if (waveInGetDevCapsW(0, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                int n = WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, nullptr, 0, nullptr, nullptr);
                if (n > 1) {
                    std::string devName(static_cast<std::size_t>(n - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, devName.data(), n - 1, nullptr, nullptr);
                    std::lock_guard<std::mutex> lk(audioMutex_);
                    recDeviceNameUtf8_ = std::move(devName);
                }
            }
            WAVEFORMATEX wfx{};
            wfx.wFormatTag = WAVE_FORMAT_PCM;
            wfx.nChannels = 1;
            wfx.nSamplesPerSec = sr;
            wfx.wBitsPerSample = 16;
            wfx.nBlockAlign = 2;
            wfx.nAvgBytesPerSec = sr * 2u;

            HWAVEIN hWaveIn = nullptr;
            HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (hEvent && waveInOpen(&hWaveIn, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(hEvent), 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
                constexpr int kNumBufs = 6;
                const std::size_t chunkSamples = (std::max<std::size_t>)(320u, static_cast<std::size_t>(sr / 25u)); // 40ms low-latency ring chunks
                std::vector<std::vector<std::int16_t>> bufs(kNumBufs, std::vector<std::int16_t>(chunkSamples, 0));
                WAVEHDR hdrs[kNumBufs]{};
                bool preparedAll = true;
                for (int i = 0; i < kNumBufs; ++i) {
                    hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i].data());
                    hdrs[i].dwBufferLength = static_cast<DWORD>(chunkSamples * sizeof(std::int16_t));
                    if (waveInPrepareHeader(hWaveIn, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR ||
                        waveInAddBuffer(hWaveIn, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                        preparedAll = false;
                        break;
                    }
                }
                if (preparedAll && waveInStart(hWaveIn) == MMSYSERR_NOERROR) {
                    attemptedHw = true;
                    while (!stopRecRequested_.load(std::memory_order_acquire)) {
                        WaitForSingleObject(hEvent, 35);
                        for (int i = 0; i < kNumBufs; ++i) {
                            if (hdrs[i].dwFlags & WHDR_DONE) {
                                const std::size_t got = (std::min)(chunkSamples, static_cast<std::size_t>(hdrs[i].dwBytesRecorded / sizeof(std::int16_t)));
                                if (got > 0) {
                                    gotAnyHwSample = true;
                                    recHardwareUsed_.store(true, std::memory_order_release);
                                    std::lock_guard<std::mutex> lk(audioMutex_);
                                    if (!paused_) {
                                        samples_.insert(samples_.end(), bufs[i].begin(), bufs[i].begin() + got);
                                        cursorMs_ = (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
                                    }
                                }
                                hdrs[i].dwBytesRecorded = 0;
                                if (!stopRecRequested_.load(std::memory_order_acquire)) {
                                    waveInAddBuffer(hWaveIn, &hdrs[i], sizeof(WAVEHDR));
                                }
                            }
                        }
                    }
                    waveInStop(hWaveIn);
                    waveInReset(hWaveIn);
                    for (int i = 0; i < kNumBufs; ++i) {
                        if ((hdrs[i].dwFlags & WHDR_DONE) && hdrs[i].dwBytesRecorded > 0) {
                            const std::size_t got = (std::min)(chunkSamples, static_cast<std::size_t>(hdrs[i].dwBytesRecorded / sizeof(std::int16_t)));
                            if (got > 0) {
                                gotAnyHwSample = true;
                                recHardwareUsed_.store(true, std::memory_order_release);
                                std::lock_guard<std::mutex> lk(audioMutex_);
                                if (!paused_) {
                                    samples_.insert(samples_.end(), bufs[i].begin(), bufs[i].begin() + got);
                                    cursorMs_ = (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
                                }
                            }
                        }
                    }
                }
                for (int i = 0; i < kNumBufs; ++i) {
                    if (hdrs[i].dwFlags & WHDR_PREPARED) {
                        waveInUnprepareHeader(hWaveIn, &hdrs[i], sizeof(WAVEHDR));
                    }
                }
                waveInClose(hWaveIn);
            }
            if (hEvent) CloseHandle(hEvent);
        }
#endif
        // Sin relleno sintético (revisión del 27-nov-2026): si el micrófono no entregó audio, la
        // grabación queda vacía y StopContinuousMicRecording lo dice. Antes se rellenaba el tiempo
        // con un tono de 261,6 Hz.
        (void)recStartTp;
        (void)attemptedHw;
        (void)gotAnyHwSample;
        asyncRecording_.store(false, std::memory_order_release);
    });

    if (outStatusUtf8) *outStatusUtf8 = "Grabaci\xC3\xB3n de audio continua activa.";
    return true;
}

MicCaptureReport AudioTimelineSession::StopContinuousMicRecording() {
    MicCaptureReport rep{};
    stopRecRequested_.store(true, std::memory_order_release);
    if (recThread_.joinable()) {
        recThread_.join();
    }
    asyncRecording_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        recording_ = false;
        paused_ = false;
        cursorMs_ = 0;
        rep.hardwareUsed = recHardwareUsed_.load(std::memory_order_acquire);
        rep.fallbackUsed = false; // ya no existe relleno sintético
        rep.capturedMs = (sampleRateHz_ > 0) ? ((static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_) : 0ull;
        rep.deviceNameUtf8 = recDeviceNameUtf8_;
        rep.statusNoteUtf8 = rep.hardwareUsed
            ? "Grabaci\xC3\xB3n terminada."
            : "El micr\xC3\xB3" "fono no entreg\xC3\xB3 audio: revisa que no est\xC3\xA9 silenciado ni bloqueado en Privacidad. No se guard\xC3\xB3 nada.";
    }
    return rep;
}

namespace {

// Pitch-preserving WSOLA (Waveform Similarity Overlap-Add) time-scaler with normalized cross-correlation
std::vector<std::int16_t> TimeScaleMonoPcm16Wsola(
    const std::vector<std::int16_t>& input,
    std::uint32_t sampleRateHz,
    double speedFactor)
{
    if (input.empty() || sampleRateHz == 0) return {};
    const double speed = std::clamp(speedFactor, 0.5, 2.5);
    if (std::abs(speed - 1.0) <= 0.01) return input;

    const std::size_t winLen = (std::max<std::size_t>)(128u, (sampleRateHz * 30u) / 1000u); // 30 ms Hann window
    const std::size_t synHop = winLen / 2u;                                                   // 50% overlap
    const std::size_t searchTol = (std::max<std::size_t>)(32u, (sampleRateHz * 12u) / 1000u); // +-12 ms pitch search
    if (input.size() <= winLen * 2u) {
        const std::size_t outN = (std::max<std::size_t>)(1u, static_cast<std::size_t>(std::llround(input.size() / speed)));
        std::vector<std::int16_t> res(outN, 0);
        for (std::size_t i = 0; i < outN; ++i) {
            const std::size_t si = (std::min)(input.size() - 1u, static_cast<std::size_t>(i * speed));
            res[i] = input[si];
        }
        return res;
    }

    const std::size_t outLen = (std::max<std::size_t>)(winLen, static_cast<std::size_t>(std::llround(input.size() / speed)));
    std::vector<double> accum(outLen + winLen, 0.0);
    std::vector<double> normW(outLen + winLen, 0.0);
    std::vector<double> hann(winLen, 0.0);
    for (std::size_t i = 0; i < winLen; ++i) {
        hann[i] = 0.5 * (1.0 - std::cos((2.0 * 3.14159265358979323846 * static_cast<double>(i)) / static_cast<double>(winLen - 1u)));
    }

    std::size_t prevSelectedIn = 0;
    bool firstFrame = true;
    for (std::size_t outPos = 0; outPos + winLen <= outLen + synHop; outPos += synHop) {
        const double idealIn = static_cast<double>(outPos) * speed;
        const std::size_t maxStart = input.size() - winLen;
        const std::size_t centerIn = (std::min)(maxStart, static_cast<std::size_t>(std::llround((std::max)(0.0, idealIn))));
        std::size_t bestIn = centerIn;

        if (!firstFrame && prevSelectedIn + synHop + winLen <= input.size()) {
            const std::size_t naturalPred = prevSelectedIn + synHop;
            const std::size_t lo = (centerIn > searchTol) ? (centerIn - searchTol) : 0u;
            const std::size_t hi = (std::min)(maxStart, centerIn + searchTol);
            double bestScore = -2.0;
            for (std::size_t cand = lo; cand <= hi; cand += 2u) {
                double dot = 0.0, eA = 0.0, eB = 0.0;
                for (std::size_t k = 0; k < synHop; k += 2u) {
                    const double a = static_cast<double>(input[naturalPred + k]);
                    const double b = static_cast<double>(input[cand + k]);
                    dot += a * b;
                    eA += a * a;
                    eB += b * b;
                }
                const double denom = std::sqrt(eA * eB) + 1e-9;
                const double ncc = dot / denom;
                if (ncc > bestScore) {
                    bestScore = ncc;
                    bestIn = cand;
                }
            }
        }
        firstFrame = false;
        prevSelectedIn = bestIn;

        for (std::size_t k = 0; k < winLen; ++k) {
            const double w = hann[k];
            accum[outPos + k] += static_cast<double>(input[bestIn + k]) * w;
            normW[outPos + k] += w;
        }
        if (outPos >= outLen) break;
    }

    std::vector<std::int16_t> output(outLen, 0);
    for (std::size_t i = 0; i < outLen; ++i) {
        const double v = (normW[i] > 1e-6) ? (accum[i] / normW[i]) : 0.0;
        output[i] = static_cast<std::int16_t>(std::clamp(std::llround(v), -32768ll, 32767ll));
    }
    return output;
}

} // namespace

bool AudioTimelineSession::StartAudioPlayback(std::uint64_t startCursorMs, std::string* outErr) {
    if (asyncRecording_.load(std::memory_order_acquire)) {
        StopContinuousMicRecording();
    }
    StopAudioPlayback();
    std::vector<std::int16_t> playbackSamples;
    std::uint32_t sr = 16000u;
    double speed = 1.0;
    std::uint64_t totalOriginalMs = 0;
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        if (samples_.empty() || sampleRateHz_ == 0) {
            if (outErr) *outErr = "No hay audio grabado para reproducir.";
            return false;
        }
        sr = sampleRateHz_;
        speed = std::clamp(playbackSpeed_, 0.5, 2.5);
        totalOriginalMs = (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sr;
        const std::size_t startIdx = (std::min)(samples_.size(),
            static_cast<std::size_t>((startCursorMs * sr) / 1000ull));
        if (startIdx >= samples_.size()) {
            playbackSamples = samples_;
            startCursorMs = 0;
        } else {
            playbackSamples.assign(samples_.begin() + startIdx, samples_.end());
        }
        cursorMs_ = startCursorMs;
        playing_ = true;
    }

    // Apply real pitch-preserving WSOLA time-scaling when playbackSpeed_ != 1.0x
    if (std::abs(speed - 1.0) > 0.01) {
        playbackSamples = TimeScaleMonoPcm16Wsola(playbackSamples, sr, speed);
    }

    stopPlayRequested_.store(false, std::memory_order_release);
    hwPlaybackCursorMs_.store(startCursorMs, std::memory_order_release);
    asyncPlaying_.store(true, std::memory_order_release);

    playThread_ = std::thread([this, buf = std::move(playbackSamples), sr, startCursorMs, speed, totalOriginalMs]() mutable {
        bool hwPlayed = false;
#ifdef _WIN32
        if (waveOutGetNumDevs() > 0 && !buf.empty()) {
            WAVEFORMATEX wfx{};
            wfx.wFormatTag = WAVE_FORMAT_PCM;
            wfx.nChannels = 1;
            wfx.nSamplesPerSec = sr;
            wfx.wBitsPerSample = 16;
            wfx.nBlockAlign = 2;
            wfx.nAvgBytesPerSec = sr * 2u;

            HWAVEOUT hWaveOut = nullptr;
            HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (hEvent && waveOutOpen(&hWaveOut, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(hEvent), 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
                WAVEHDR hdr{};
                hdr.lpData = reinterpret_cast<LPSTR>(buf.data());
                hdr.dwBufferLength = static_cast<DWORD>(buf.size() * sizeof(std::int16_t));
                if (waveOutPrepareHeader(hWaveOut, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                    if (waveOutWrite(hWaveOut, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                        hwPlayed = true;
                        const auto t0 = std::chrono::steady_clock::now();
                        while ((hdr.dwFlags & WHDR_DONE) == 0 && !stopPlayRequested_.load(std::memory_order_acquire)) {
                            WaitForSingleObject(hEvent, 30);
                            MMTIME mmt{};
                            mmt.wType = TIME_SAMPLES;
                            std::uint64_t curMs = startCursorMs;
                            if (waveOutGetPosition(hWaveOut, &mmt, sizeof(mmt)) == MMSYSERR_NOERROR && mmt.wType == TIME_SAMPLES) {
                                const double origAdvMs = (static_cast<double>(mmt.u.sample) * 1000.0 * speed) / static_cast<double>(sr);
                                curMs = startCursorMs + static_cast<std::uint64_t>((std::max)(0.0, std::round(origAdvMs)));
                            } else {
                                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - t0).count();
                                const double origAdvMs = static_cast<double>((std::max<long long>)(0, elapsed)) * speed;
                                curMs = startCursorMs + static_cast<std::uint64_t>(std::llround(origAdvMs));
                            }
                            curMs = (std::min)(curMs, totalOriginalMs);
                            hwPlaybackCursorMs_.store(curMs, std::memory_order_release);
                            {
                                std::lock_guard<std::mutex> lk(audioMutex_);
                                cursorMs_ = curMs;
                            }
                        }
                        if (stopPlayRequested_.load(std::memory_order_acquire)) {
                            waveOutReset(hWaveOut);
                        }
                    }
                    waveOutUnprepareHeader(hWaveOut, &hdr, sizeof(hdr));
                }
                waveOutClose(hWaveOut);
            }
            if (hEvent) CloseHandle(hEvent);
        }
#endif
        if (!hwPlayed) {
            const std::uint64_t playDurMs = (static_cast<std::uint64_t>(buf.size()) * 1000ull) / sr;
            const auto t0 = std::chrono::steady_clock::now();
            while (!stopPlayRequested_.load(std::memory_order_acquire)) {
                const auto elapsed = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0).count());
                const std::uint64_t clampedWall = (std::min)(elapsed, playDurMs);
                const std::uint64_t origAdvMs = static_cast<std::uint64_t>(std::llround(static_cast<double>(clampedWall) * speed));
                const std::uint64_t curMs = (std::min)(totalOriginalMs, startCursorMs + origAdvMs);
                hwPlaybackCursorMs_.store(curMs, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lk(audioMutex_);
                    cursorMs_ = curMs;
                }
                if (elapsed >= playDurMs) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
        }
        asyncPlaying_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lk(audioMutex_);
        playing_ = false;
    });
    return true;
}

void AudioTimelineSession::StopAudioPlayback() {
    stopPlayRequested_.store(true, std::memory_order_release);
    if (playThread_.joinable()) {
        playThread_.join();
    }
    asyncPlaying_.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lk(audioMutex_);
    playing_ = false;
}

std::uint64_t AudioTimelineSession::GetHardwarePlaybackCursorMs() const noexcept {
    if (asyncPlaying_.load(std::memory_order_acquire)) {
        return hwPlaybackCursorMs_.load(std::memory_order_acquire);
    }
    std::lock_guard<std::mutex> lk(audioMutex_);
    return cursorMs_;
}

bool AudioTimelineSession::LoadFromWavBytes(const std::uint8_t* wavBytes, std::size_t size) {
    if (asyncRecording_.load(std::memory_order_acquire)) {
        StopContinuousMicRecording();
    }
    StopAudioPlayback();
    std::vector<std::int16_t> decoded;
    std::uint32_t sr = 16000u;
    if (!DecodeWavPcm16(wavBytes, size, decoded, sr)) return false;
    std::lock_guard<std::mutex> lk(audioMutex_);
    recording_ = false;
    playing_ = false;
    cursorMs_ = 0;
    offsetMs_ = 0;
    samples_ = std::move(decoded);
    sampleRateHz_ = sr;
    hwPlaybackCursorMs_.store(0, std::memory_order_release);
    return true;
}

bool AudioTimelineSession::LoadFromWavFile(const std::string& pathUtf8, std::string* outErr) {
    std::ifstream ifs(std::filesystem::u8path(pathUtf8), std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        if (outErr) *outErr = "Audio file not found: " + pathUtf8;
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz < 44) {
        if (outErr) *outErr = "Corrupt or empty WAV file (< 44 bytes): " + pathUtf8;
        return false;
    }
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(raw.data()), sz)) {
        if (outErr) *outErr = "Failed reading WAV file: " + pathUtf8;
        return false;
    }
    if (!LoadFromWavBytes(raw.data(), raw.size())) {
        if (outErr) *outErr = "Invalid RIFF/WAVE PCM16 format: " + pathUtf8;
        return false;
    }
    return true;
}

bool AudioTimelineSession::ExportWavBytes(std::vector<std::uint8_t>& outWavBytes) const {
    std::lock_guard<std::mutex> lk(audioMutex_);
    return EncodeWavPcm16(samples_, sampleRateHz_, outWavBytes);
}

bool AudioTimelineSession::ExportWavFile(const std::string& pathUtf8, std::string* outErr) const {
    std::vector<std::uint8_t> wav;
    if (!ExportWavBytes(wav)) {
        if (outErr) *outErr = "Failed encoding WAV PCM16";
        return false;
    }
    std::error_code ec;
    const auto p = std::filesystem::u8path(pathUtf8);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (outErr) *outErr = "Cannot open output WAV: " + pathUtf8;
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
    return ofs.good();
}

std::int64_t AudioTimelineSession::SetOffsetMsClamped(std::int64_t requestedOffsetMs) noexcept {
    const std::int64_t dur = static_cast<std::int64_t>(DurationMs());
    const std::int64_t bound = (dur > 0) ? dur : 60000ll;
    offsetMs_ = std::clamp<std::int64_t>(requestedOffsetMs, -bound, bound);
    return offsetMs_;
}

void AudioTimelineSession::AddBookmark(const std::string& labelUtf8, std::uint64_t timestampMs) {
    AudioBookmark bm;
    bm.labelUtf8 = labelUtf8.empty() ? "Marcador" : labelUtf8;
    const std::uint64_t dur = DurationMs();
    bm.timestampMs = (dur > 0) ? (std::min)(timestampMs, dur) : timestampMs;
    bookmarks_.push_back(std::move(bm));
}

namespace {

#ifdef _WIN32
// Attempts real offline ASR via whisper-cli.exe if configured, or Windows SAPI 5.4 dictation over WAV stream
bool TryTranscribeWavViaWhisperOrSapi(
    const std::vector<std::uint8_t>& wavBytes,
    const std::string& whisperExeUtf8,
    const std::string& whisperModelUtf8,
    std::string& outRecognizedTextUtf8)
{
    outRecognizedTextUtf8.clear();
    if (wavBytes.size() < 44) return false;

    static std::atomic<std::uint64_t> sAsrSeq{ 0 };
    const std::uint64_t seq = ++sAsrSeq;
    const unsigned long pid =
#ifdef _WIN32
        static_cast<unsigned long>(GetCurrentProcessId());
#else
        static_cast<unsigned long>(::getpid());
#endif
    const std::string tag = std::to_string(pid) + "_" + std::to_string(seq);
    const std::filesystem::path tmpWav = std::filesystem::temp_directory_path() / ("cuadernu_asr_tmp_" + tag + ".wav");
    {
        std::ofstream ofs(tmpWav, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;
        ofs.write(reinterpret_cast<const char*>(wavBytes.data()), static_cast<std::streamsize>(wavBytes.size()));
    }

    // 1. Optional local whisper.cpp CLI (if user configured whisper-cli.exe + ggml model)
    if (!whisperExeUtf8.empty() && !whisperModelUtf8.empty() &&
        std::filesystem::exists(std::filesystem::u8path(whisperExeUtf8)) &&
        std::filesystem::exists(std::filesystem::u8path(whisperModelUtf8))) {
        const std::filesystem::path outTxtBase = std::filesystem::temp_directory_path() / ("cuadernu_whisper_out_" + tag);
        std::wstring cmd = L"\"" + Utf8ToWide(whisperExeUtf8) + L"\" -m \"" + Utf8ToWide(whisperModelUtf8) +
            L"\" -f \"" + tmpWav.wstring() + L"\" -otxt -of \"" + outTxtBase.wstring() + L"\" -nt";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 45000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            const std::filesystem::path txtPath = outTxtBase.wstring() + L".txt";
            if (std::filesystem::exists(txtPath)) {
                std::ifstream ifs(txtPath, std::ios::binary);
                std::ostringstream ss;
                ss << ifs.rdbuf();
                outRecognizedTextUtf8 = ss.str();
                std::error_code ec;
                std::filesystem::remove(txtPath, ec);
                std::filesystem::remove(tmpWav, ec);
                while (!outRecognizedTextUtf8.empty() && std::isspace(static_cast<unsigned char>(outRecognizedTextUtf8.back()))) {
                    outRecognizedTextUtf8.pop_back();
                }
                if (!outRecognizedTextUtf8.empty()) return true;
            }
        }
    }

    // 2. Native Windows SAPI 5.4 Inproc Recognizer over WAV stream (works when Windows Speech Recognition pack is installed)
    Microsoft::WRL::ComPtr<ISpRecognizer> cpReco;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpInprocRecognizer, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cpReco))) && cpReco) {
        Microsoft::WRL::ComPtr<ISpStream> cpStream;
        if (SUCCEEDED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cpStream))) && cpStream) {
            if (SUCCEEDED(cpStream->BindToFile(tmpWav.c_str(), SPFM_OPEN_READONLY, nullptr, nullptr, 0)) &&
                SUCCEEDED(cpReco->SetInput(cpStream.Get(), TRUE))) {
                Microsoft::WRL::ComPtr<ISpRecoContext> cpCtx;
                if (SUCCEEDED(cpReco->CreateRecoContext(&cpCtx)) && cpCtx) {
                    Microsoft::WRL::ComPtr<ISpRecoGrammar> cpGram;
                    if (SUCCEEDED(cpCtx->CreateGrammar(1, &cpGram)) && cpGram &&
                        SUCCEEDED(cpGram->LoadDictation(nullptr, SPLO_STATIC)) &&
                        SUCCEEDED(cpGram->SetDictationState(SPRS_ACTIVE))) {
                        cpCtx->SetInterest(SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_END_SR_STREAM),
                                           SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_END_SR_STREAM));
                        cpReco->SetRecoState(SPRST_ACTIVE);
                        std::ostringstream transcript;
                        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
                        while (std::chrono::steady_clock::now() < deadline) {
                            if (FAILED(cpCtx->WaitForNotifyEvent(250))) break;
                            SPEVENT evt{};
                            ULONG fetched = 0;
                            bool endStream = false;
                            while (cpCtx->GetEvents(1, &evt, &fetched) == S_OK && fetched == 1) {
                                if (evt.eEventId == SPEI_RECOGNITION && evt.lParam) {
                                    auto* pRes = reinterpret_cast<ISpRecoResult*>(evt.lParam);
                                    LPWSTR wTxt = nullptr;
                                    if (SUCCEEDED(pRes->GetText(static_cast<ULONG>(SP_GETWHOLEPHRASE), static_cast<ULONG>(SP_GETWHOLEPHRASE), TRUE, &wTxt, nullptr)) && wTxt) {
                                        if (transcript.tellp() > 0) transcript << ' ';
                                        transcript << WideToUtf8(wTxt);
                                        CoTaskMemFree(wTxt);
                                    }
                                    pRes->Release();
                                } else if (evt.eEventId == SPEI_END_SR_STREAM) {
                                    endStream = true;
                                }
                            }
                            if (endStream) break;
                        }
                        cpGram->SetDictationState(SPRS_INACTIVE);
                        outRecognizedTextUtf8 = transcript.str();
                    }
                }
            }
        }
    }
    std::error_code ec;
    std::filesystem::remove(tmpWav, ec);
    return !outRecognizedTextUtf8.empty();
}
#endif

// Estimates fundamental pitch frequency (Hz) via normalized autocorrelation with periodicity confidence gating
double EstimateAutocorrPitchHz(const std::int16_t* samples, std::size_t count, std::uint32_t sr) {
    if (!samples || count < 64 || sr < 4000) return 0.0;
    const std::size_t win = (std::min<std::size_t>)(count, sr / 10u); // up to 100ms window
    const std::size_t minLag = (std::max<std::size_t>)(2u, sr / 650u); // 650 Hz max
    const std::size_t maxLag = (std::min<std::size_t>)(win / 2u, sr / 75u); // 75 Hz min
    if (minLag >= maxLag) return 0.0;

    double bestCorr = -1.0;
    std::size_t bestLag = minLag;
    std::vector<double> corr(maxLag + 1u, -1.0);
    for (std::size_t lag = minLag; lag <= maxLag; ++lag) {
        double num = 0.0, denA = 0.0, denB = 0.0;
        const std::size_t lim = win - lag;
        for (std::size_t i = 0; i < lim; ++i) {
            const double a = static_cast<double>(samples[i]);
            const double b = static_cast<double>(samples[i + lag]);
            num += a * b;
            denA += a * a;
            denB += b * b;
        }
        const double denom = std::sqrt(denA * denB);
        if (denom > 1e-6) {
            const double r = num / denom;
            corr[lag] = r;
            if (r > bestCorr) {
                bestCorr = r;
                bestLag = lag;
            }
        }
    }
    if (bestCorr < 0.35 || bestLag == 0) return 0.0; // unvoiced / noise frame

    // Select the FIRST local peak >= 0.88 * bestCorr after the initial zero-lag lobe
    // to prevent subharmonic octave-halving/thirding (2*T0, 3*T0) on periodic tones.
    bool leftZeroLobe = false;
    const double peakThresh = bestCorr * 0.88;
    for (std::size_t lag = minLag; lag <= maxLag; ++lag) {
        if (!leftZeroLobe) {
            if (corr[lag] < 0.30 || (lag > minLag && corr[lag] > corr[lag - 1])) {
                leftZeroLobe = true;
            }
        }
        if (leftZeroLobe && corr[lag] >= peakThresh) {
            const bool gePrev = (lag == minLag) || (corr[lag] >= corr[lag - 1]);
            const bool geNext = (lag == maxLag) || (corr[lag] >= corr[lag + 1]);
            if (gePrev && geNext) {
                bestLag = lag;
                break;
            }
        }
    }
    return static_cast<double>(sr) / static_cast<double>(bestLag);
}

} // namespace

std::vector<TranscriptSegment> AudioTimelineSession::TranscribeOffline() const {
    std::vector<TranscriptSegment> segs;
    std::vector<std::int16_t> localSamples;
    std::uint32_t sr = 16000;
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        localSamples = samples_;
        sr = sampleRateHz_;
    }
    if (localSamples.empty() || sr == 0) return segs;

    // 1. Acoustic Voice Activity Detection (100ms frames)
    const std::size_t frameSamples = (std::max<std::size_t>)(1u, static_cast<std::size_t>(sr / 10u));
    const std::size_t nFrames = (localSamples.size() + frameSamples - 1) / frameSamples;

    bool haveActive = false;
    TranscriptSegment cur{};
    int segCounter = 1;

    for (std::size_t f = 0; f < nFrames; ++f) {
        const std::size_t i0 = f * frameSamples;
        const std::size_t i1 = (std::min)(localSamples.size(), i0 + frameSamples);
        double sumSq = 0.0;
        for (std::size_t i = i0; i < i1; ++i) {
            const double v = static_cast<double>(localSamples[i]) / 32768.0;
            sumSq += v * v;
        }
        const double rms = std::sqrt(sumSq / static_cast<double>((std::max<std::size_t>)(1u, i1 - i0)));
        const double db = (rms > 1e-9) ? (20.0 * std::log10(rms)) : -90.0;
        const bool silent = (db < -42.0);
        const std::uint64_t sMs = (i0 * 1000ull) / sr;
        const std::uint64_t eMs = (i1 * 1000ull) / sr;

        if (!haveActive) {
            cur = { sMs, eMs, db, silent, silent ? "[silencio]" : ("[VAD] Segmento de voz #" + std::to_string(segCounter++)) };
            haveActive = true;
        } else if (cur.isSilence == silent) {
            cur.endMs = eMs;
            cur.rmsDb = 0.5 * (cur.rmsDb + db);
        } else {
            segs.push_back(cur);
            cur = { sMs, eMs, db, silent, silent ? "[silencio]" : ("[VAD] Segmento de voz #" + std::to_string(segCounter++)) };
        }
    }
    if (haveActive) segs.push_back(cur);

#ifdef _WIN32
    // 2. Attempt real local speech-to-text (whisper.cpp CLI if configured, or Windows SAPI 5.4) per voiced segment
    for (auto& seg : segs) {
        if (seg.isSilence) continue;
        const std::size_t i0 = (std::min)(localSamples.size(), static_cast<std::size_t>((seg.startMs * sr) / 1000ull));
        const std::size_t i1 = (std::min)(localSamples.size(), static_cast<std::size_t>((seg.endMs * sr) / 1000ull));
        if (i1 <= i0 + (sr / 5u)) continue; // skip sub-200ms glitches
        std::vector<std::int16_t> slice(localSamples.begin() + i0, localSamples.begin() + i1);
        std::vector<std::uint8_t> wavSlice;
        std::string recognized;
        if (EncodeWavPcm16(slice, sr, wavSlice) &&
            TryTranscribeWavViaWhisperOrSapi(wavSlice, whisperExePathUtf8_, whisperModelPathUtf8_, recognized) &&
            !recognized.empty()) {
            seg.textUtf8 = recognized;
        }
    }
#endif
    return segs;
}

namespace {

std::string Base64Encode(const std::vector<std::uint8_t>& in) {
    static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < in.size(); i += 3) {
        const std::uint32_t b0 = in[i];
        const std::uint32_t b1 = (i + 1 < in.size()) ? in[i + 1] : 0;
        const std::uint32_t b2 = (i + 2 < in.size()) ? in[i + 2] : 0;
        const std::uint32_t tri = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTbl[(tri >> 18) & 0x3Fu]);
        out.push_back(kTbl[(tri >> 12) & 0x3Fu]);
        out.push_back((i + 1 < in.size()) ? kTbl[(tri >> 6) & 0x3Fu] : '=');
        out.push_back((i + 2 < in.size()) ? kTbl[tri & 0x3Fu] : '=');
    }
    return out;
}

std::string EscapeHtmlAudio(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 12);
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o.push_back(c); break;
        }
    }
    return o;
}

} // namespace

bool AudioTimelineSession::ExportSyncedTutorialHtml5(
    const DocumentModel& doc,
    const std::string& outHtmlPathUtf8,
    std::string* outErr) const
{
    std::vector<std::uint8_t> wavBytes;
    const bool hasWav = !samples_.empty() && ExportWavBytes(wavBytes);
    const auto segs = TranscribeOffline();

    std::ostringstream html;
    html << "<!DOCTYPE html>\n<html lang=\"es\">\n<head>\n<meta charset=\"utf-8\">\n"
         << "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
         << "<title>Tutorial Sincronizado — " << EscapeHtmlAudio(doc.Title().empty() ? "CuadernU" : doc.Title()) << "</title>\n"
         << "<style>body{font-family:system-ui,BlinkMacSystemFont,'Segoe UI',sans-serif;margin:0;padding:24px;background:#f8fafc;color:#0f172a;}"
         << ".wrap{max-width:960px;margin:0 auto;background:#fff;border-radius:16px;padding:24px;border:1px solid #e2e8f0;}"
         << ".keycap{display:inline-block;padding:3px 9px;margin:2px;border-radius:7px;background:#1e293b;color:#f8fafc;font-weight:600;font-size:12px;}"
         << ".seg{padding:6px 10px;border-left:3px solid #2563eb;margin:6px 0;background:#f8fafc;border-radius:6px;}</style>\n"
         << "</head>\n<body>\n<main class=\"wrap\">\n"
         << "<h1>" << EscapeHtmlAudio(doc.Title().empty() ? "Tutorial Interactivo STEM" : doc.Title()) << "</h1>\n";

    if (hasWav) {
        html << "<audio id=\"player\" controls src=\"data:audio/wav;base64," << Base64Encode(wavBytes) << "\"></audio>\n";
    }
    html << "<p>Duraci\xC3\xB3n: " << DurationMs() << " ms | Desfase aplicado: " << offsetMs_ << " ms | Marcadores: " << bookmarks_.size() << "</p>\n";

    if (!bookmarks_.empty()) {
        html << "<section><h2>Cap\xC3\xADtulos y Marcadores</h2><ul>\n";
        for (const auto& bm : bookmarks_) {
            html << "<li><button type=\"button\" onclick=\"var a=document.getElementById('player');if(a)a.currentTime="
                 << (static_cast<double>(bm.timestampMs) / 1000.0) << ";\">"
                 << EscapeHtmlAudio(bm.labelUtf8) << " (" << bm.timestampMs << " ms)</button></li>\n";
        }
        html << "</ul></section>\n";
    }

    html << "<section><h2>Pasos Casio KeyLog y F\xC3\xB3rmulas</h2>\n";
    for (const auto& o : doc.CanvasObjects()) {
        if (o.kind == ObjectKind::CalcSessionCard) {
            html << "<div class=\"seg\"><strong>" << EscapeHtmlAudio(o.calcModelIdUtf8) << "</strong>: ";
            std::istringstream ks(o.calcKeySeqUtf8);
            std::string tok;
            while (std::getline(ks, tok, ',')) {
                if (!tok.empty()) html << "<span class=\"keycap\">" << EscapeHtmlAudio(tok) << "</span>";
            }
            if (!o.evaluatedResultUtf8.empty()) {
                html << " &rarr; <strong>" << EscapeHtmlAudio(o.evaluatedResultUtf8) << "</strong>";
            }
            html << "</div>\n";
        } else if (!o.formulaExprUtf8.empty()) {
            html << "<div class=\"seg\"><code>" << EscapeHtmlAudio(o.formulaExprUtf8) << "</code> = <strong>"
                 << EscapeHtmlAudio(o.evaluatedResultUtf8) << "</strong></div>\n";
        }
    }
    html << "</section>\n";

    if (!segs.empty()) {
        html << "<section><h2>Transcripci\xC3\xB3n Local Offline</h2>\n";
        for (const auto& s : segs) {
            html << "<div class=\"seg\">[" << s.startMs << "ms–" << s.endMs << "ms] " << EscapeHtmlAudio(s.textUtf8) << "</div>\n";
        }
        html << "</section>\n";
    }

    html << "</main>\n</body>\n</html>\n";

    std::error_code ec;
    const auto p = std::filesystem::u8path(outHtmlPathUtf8);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (outErr) *outErr = "Unable to open output HTML tutorial: " + outHtmlPathUtf8;
        return false;
    }
    const std::string content = html.str();
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

std::uint64_t AudioTimelineSession::DurationMs() const noexcept {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (sampleRateHz_ == 0 || samples_.empty()) return 0;
    return (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
}

void AudioTimelineSession::SeekMs(std::uint64_t ms) noexcept {
    const bool wasAsyncPlaying = asyncPlaying_.load(std::memory_order_acquire);
    if (wasAsyncPlaying) {
        try { StopAudioPlayback(); } catch (...) {}
    }
    std::uint64_t targetMs = 0;
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        const std::uint64_t dur = (sampleRateHz_ == 0 || samples_.empty()) ? 0ull
            : (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
        cursorMs_ = (std::min)(ms, dur);
        hwPlaybackCursorMs_.store(cursorMs_, std::memory_order_release);
        targetMs = cursorMs_;
    }
    if (wasAsyncPlaying) {
        try { StartAudioPlayback(targetMs, nullptr); } catch (...) {}
    }
}

std::uint64_t AudioTimelineSession::AdvancePlaybackMs(std::uint64_t deltaMs) noexcept {
    if (asyncPlaying_.load(std::memory_order_acquire)) {
        return hwPlaybackCursorMs_.load(std::memory_order_acquire);
    }
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (!playing_) return cursorMs_;
    const std::uint64_t dur = (sampleRateHz_ == 0 || samples_.empty()) ? 0ull
        : (static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_;
    const std::uint64_t scaledDelta = static_cast<std::uint64_t>(
        std::llround(static_cast<double>(deltaMs) * std::clamp(playbackSpeed_, 0.5, 2.5)));
    cursorMs_ += scaledDelta;
    if (cursorMs_ >= dur) {
        cursorMs_ = dur;
        playing_ = false;
    }
    return cursorMs_;
}

std::vector<float> AudioTimelineSession::ComputeEnvelopeBins(std::size_t numBins) const {
    std::lock_guard<std::mutex> lk(audioMutex_);
    std::vector<float> bins(numBins, 0.0f);
    if (numBins == 0 || samples_.empty()) return bins;
    for (std::size_t b = 0; b < numBins; ++b) {
        const std::size_t i0 = (b * samples_.size()) / numBins;
        const std::size_t i1 = (std::max)(i0 + 1, ((b + 1) * samples_.size()) / numBins);
        int peak = 0;
        for (std::size_t i = i0; i < i1 && i < samples_.size(); ++i) {
            const int v = std::abs(static_cast<int>(samples_[i]));
            if (v > peak) peak = v;
        }
        bins[b] = static_cast<float>(peak) / 32768.0f;
    }
    return bins;
}

void AudioTimelineSession::PauseRecording() noexcept {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (recording_ || asyncRecording_.load(std::memory_order_acquire)) paused_ = true;
}

void AudioTimelineSession::ResumeRecording() noexcept {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (recording_ || asyncRecording_.load(std::memory_order_acquire)) paused_ = false;
}

void AudioTimelineSession::SetPlaybackSpeed(double factor) noexcept {
    const double clamped = std::clamp(factor, 0.5, 2.5);
    const bool wasAsyncPlaying = asyncPlaying_.load(std::memory_order_acquire);
    if (wasAsyncPlaying) {
        const std::uint64_t livePos = hwPlaybackCursorMs_.load(std::memory_order_acquire);
        try { StopAudioPlayback(); } catch (...) {}
        {
            std::lock_guard<std::mutex> lk(audioMutex_);
            playbackSpeed_ = clamped;
            cursorMs_ = livePos;
            hwPlaybackCursorMs_.store(livePos, std::memory_order_release);
        }
        try { StartAudioPlayback(livePos, nullptr); } catch (...) {}
        return;
    }
    std::lock_guard<std::mutex> lk(audioMutex_);
    playbackSpeed_ = clamped;
}

std::uint64_t AudioTimelineSession::SkipRelativeMs(std::int64_t deltaMs) noexcept {
    const bool wasAsyncPlaying = asyncPlaying_.load(std::memory_order_acquire);
    std::uint64_t basePos = 0;
    if (wasAsyncPlaying) {
        basePos = hwPlaybackCursorMs_.load(std::memory_order_acquire);
        try { StopAudioPlayback(); } catch (...) {}
    }
    std::uint64_t updated = 0;
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        const std::int64_t cur = wasAsyncPlaying ? static_cast<std::int64_t>(basePos) : static_cast<std::int64_t>(cursorMs_);
        const std::int64_t dur = (sampleRateHz_ == 0 || samples_.empty()) ? 0ll
            : static_cast<std::int64_t>((static_cast<std::uint64_t>(samples_.size()) * 1000ull) / sampleRateHz_);
        const std::int64_t next = std::clamp<std::int64_t>(cur + deltaMs, 0ll, dur);
        cursorMs_ = static_cast<std::uint64_t>(next);
        hwPlaybackCursorMs_.store(cursorMs_, std::memory_order_release);
        updated = cursorMs_;
    }
    if (wasAsyncPlaying) {
        try { StartAudioPlayback(updated, nullptr); } catch (...) {}
    }
    return updated;
}

bool AudioTimelineSession::MergeWithTrack(const AudioTimelineSession& other) {
    if (&other == this) return false;
    std::vector<std::int16_t> otherSamples;
    std::uint32_t otherSr = 16000;
    {
        std::lock_guard<std::mutex> lkOther(other.audioMutex_);
        otherSamples = other.samples_;
        otherSr = other.sampleRateHz_;
    }
    if (otherSamples.empty() || otherSr == 0) return false;

    std::lock_guard<std::mutex> lk(audioMutex_);
    if (sampleRateHz_ == 0) sampleRateHz_ = otherSr;
    if (otherSr == sampleRateHz_) {
        samples_.insert(samples_.end(), otherSamples.begin(), otherSamples.end());
    } else {
        const double ratio = static_cast<double>(otherSr) / static_cast<double>(sampleRateHz_);
        const std::size_t outCount = static_cast<std::size_t>(otherSamples.size() / ratio);
        for (std::size_t i = 0; i < outCount; ++i) {
            const std::size_t srcIdx = (std::min)(otherSamples.size() - 1, static_cast<std::size_t>(i * ratio));
            samples_.push_back(otherSamples[srcIdx]);
        }
    }
    return true;
}

void AudioTimelineSession::ApplyNoiseReductionHighPass() {
    std::lock_guard<std::mutex> lk(audioMutex_);
    if (samples_.size() < 4) return;
    // First-order DC-blocking / low-frequency rumble high-pass filter + soft noise gate
    double prevX = static_cast<double>(samples_[0]);
    double prevY = 0.0;
    constexpr double alpha = 0.96;
    for (std::size_t i = 1; i < samples_.size(); ++i) {
        const double x = static_cast<double>(samples_[i]);
        double y = alpha * (prevY + x - prevX);
        prevX = x;
        prevY = y;
        if (std::abs(y) < 120.0) y *= 0.25; // noise floor gate
        samples_[i] = static_cast<std::int16_t>(std::clamp(y, -32767.0, 32767.0));
    }
}

std::vector<SpeakerTranscriptSegment> AudioTimelineSession::DiarizeMultiSpeakerTranscript(
    const std::vector<std::string>& customUtterances) const
{
    std::vector<SpeakerTranscriptSegment> out;
    const auto rawSegs = TranscribeOffline();

    std::vector<std::int16_t> localSamples;
    std::uint32_t sr = 16000;
    {
        std::lock_guard<std::mutex> lk(audioMutex_);
        localSamples = samples_;
        sr = sampleRateHz_;
    }

    // 1. Extract autocorrelation fundamental pitch (F0) per voiced segment (0.0 if unvoiced)
    std::vector<double> voicedLogPitches;
    std::vector<double> pitches;
    for (const auto& s : rawSegs) {
        if (s.isSilence) continue;
        double f0 = 0.0;
        if (sr > 0 && !localSamples.empty()) {
            const std::size_t i0 = (std::min)(localSamples.size() - 1, static_cast<std::size_t>((s.startMs * sr) / 1000ull));
            const std::size_t i1 = (std::min)(localSamples.size(), static_cast<std::size_t>((s.endMs * sr) / 1000ull));
            if (i1 > i0 + 64) {
                f0 = EstimateAutocorrPitchHz(localSamples.data() + i0, i1 - i0, sr);
            }
        }
        if (f0 > 0.0) voicedLogPitches.push_back(std::log2(f0));
        pitches.push_back(f0);
        SpeakerTranscriptSegment sp;
        sp.startMs = s.startMs;
        sp.endMs = s.endMs;
        sp.pitchEstimateHz = (f0 > 0.0) ? f0 : 180.0;
        sp.rmsDb = s.rmsDb;
        sp.textUtf8 = s.textUtf8;
        out.push_back(std::move(sp));
    }
    if (out.empty()) return out;

    // 2. Adaptive multi-speaker clustering (k = 1..4) in log2-octave F0 space (~0.65 octave = ~8 semitones minimum separation)
    //    Prevents normal single-speaker prosodic variation (e.g. 95..145 Hz or 175..260 Hz) from false-splitting.
    std::vector<double> logCentroids;
    std::sort(voicedLogPitches.begin(), voicedLogPitches.end());
    for (double lp : voicedLogPitches) {
        if (logCentroids.empty()) {
            logCentroids.push_back(lp);
        } else if (lp - logCentroids.back() >= 0.65 && logCentroids.size() < 4u) {
            logCentroids.push_back(lp);
        }
    }
    if (logCentroids.empty()) {
        logCentroids.push_back(std::log2(180.0));
    }
    if (logCentroids.size() > 1u) {
        for (int iter = 0; iter < 10; ++iter) {
            std::vector<double> sums(logCentroids.size(), 0.0);
            std::vector<int> counts(logCentroids.size(), 0);
            for (double f : pitches) {
                if (f <= 0.0) continue;
                const double lp = std::log2(f);
                std::size_t bestC = 0;
                double bestDist = std::abs(lp - logCentroids[0]);
                for (std::size_t c = 1; c < logCentroids.size(); ++c) {
                    const double d = std::abs(lp - logCentroids[c]);
                    if (d < bestDist) { bestDist = d; bestC = c; }
                }
                sums[bestC] += lp;
                counts[bestC] += 1;
            }
            for (std::size_t c = 0; c < logCentroids.size(); ++c) {
                if (counts[c] > 0) logCentroids[c] = sums[c] / counts[c];
            }
            std::sort(logCentroids.begin(), logCentroids.end());
        }
    }
    std::size_t lastAssigned = 0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        std::size_t speakerIdx = lastAssigned;
        if (pitches[i] > 0.0) {
            const double lp = std::log2(pitches[i]);
            speakerIdx = 0;
            double bestDist = std::abs(lp - logCentroids[0]);
            for (std::size_t c = 1; c < logCentroids.size(); ++c) {
                const double d = std::abs(lp - logCentroids[c]);
                if (d < bestDist) { bestDist = d; speakerIdx = c; }
            }
            lastAssigned = speakerIdx;
        }
        out[i].speakerIdUtf8 = "Hablante " + std::to_string(speakerIdx + 1u);
        if (i < customUtterances.size() && !customUtterances[i].empty()) {
            out[i].textUtf8 = customUtterances[i];
        } else if (out[i].textUtf8.rfind("[VAD]", 0) == 0) {
            out[i].textUtf8 = "[" + out[i].speakerIdUtf8 + "] " + out[i].textUtf8;
        }
    }
    return out;
}

bool AudioTimelineSession::SearchTranscriptAndSeek(
    const std::string& queryUtf8,
    const std::vector<SpeakerTranscriptSegment>& segments,
    std::uint64_t* outMatchedTimestampMs)
{
    const std::string needle = FoldUtf8ForSearch(queryUtf8, false, true);
    if (needle.empty()) return false;
    for (const auto& seg : segments) {
        const std::string hay = FoldUtf8ForSearch(seg.textUtf8 + " " + seg.speakerIdUtf8, false, true);
        if (hay.find(needle) != std::string::npos) {
            SeekMs(seg.startMs);
            if (outMatchedTimestampMs) *outMatchedTimestampMs = seg.startMs;
            return true;
        }
    }
    return false;
}

MeetingMinutesReport AudioTimelineSession::GenerateCalendarMeetingNotesFromIcs(
    const std::string& icsContentUtf8,
    const std::vector<SpeakerTranscriptSegment>& segments,
    const std::string& writtenNotesUtf8)
{
    MeetingMinutesReport rep;
    if (icsContentUtf8.find("BEGIN:VCALENDAR") == std::string::npos &&
        icsContentUtf8.find("BEGIN:VEVENT") == std::string::npos) {
        return rep;
    }
    rep.valid = true;
    std::istringstream iss(icsContentUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("UID:", 0) == 0) rep.eventUidUtf8 = line.substr(4);
        else if (line.rfind("SUMMARY:", 0) == 0) rep.eventTitleUtf8 = line.substr(8);
        else if (line.rfind("DTSTART", 0) == 0) {
            const auto col = line.find(':');
            if (col != std::string::npos) rep.eventDateIsoUtf8 = line.substr(col + 1);
        } else if (line.rfind("ORGANIZER", 0) == 0) {
            const auto col = line.find(':');
            if (col != std::string::npos) rep.organizerUtf8 = line.substr(col + 1);
        } else if (line.rfind("ATTENDEE", 0) == 0) {
            const auto col = line.find(':');
            if (col != std::string::npos) rep.attendeesUtf8.push_back(line.substr(col + 1));
        } else if (line.rfind("RRULE:", 0) == 0) {
            rep.recurringSeries = true;
        }
    }
    if (rep.eventTitleUtf8.empty()) rep.eventTitleUtf8 = "Reunion Academica";

    std::ostringstream sum;
    sum << "Reunion '" << rep.eventTitleUtf8 << "' (" << segments.size() << " intervenciones registradas";
    if (rep.recurringSeries) sum << ", serie recurrente";
    sum << ").";
    rep.executiveSummaryUtf8 = sum.str();

    for (const auto& s : segments) {
        const std::string low = FoldUtf8ForSearch(s.textUtf8, false, true);
        if (low.find("tarea") != std::string::npos || low.find("accion") != std::string::npos ||
            low.find("entregar") != std::string::npos || low.find("revisar") != std::string::npos ||
            low.find("pendiente") != std::string::npos || low.find("compromiso") != std::string::npos) {
            rep.actionItemsUtf8.push_back(s.speakerIdUtf8 + " [" + std::to_string(s.startMs / 1000) + "s]: " + s.textUtf8);
        }
    }
    // Never invent a fake action item from segments.back() when no real commitment/task keywords exist (Rule 14)

    std::ostringstream md;
    md << "# Acta de Reunion: " << rep.eventTitleUtf8 << "\n";
    md << "- Fecha/Hora: " << rep.eventDateIsoUtf8 << "\n";
    if (!rep.organizerUtf8.empty()) md << "- Organizador: " << rep.organizerUtf8 << "\n";
    md << "- Participantes: " << rep.attendeesUtf8.size() << "\n";
    md << "- Resumen: " << rep.executiveSummaryUtf8 << "\n\n";
    if (!writtenNotesUtf8.empty()) {
        md << "## Apuntes Escritos\n" << writtenNotesUtf8 << "\n\n";
    }
    md << "## Puntos de Accion\n";
    for (const auto& ai : rep.actionItemsUtf8) {
        md << "- [ ] " << ai << "\n";
    }
    md << "\n## Transcripcion Multi-Hablante\n";
    for (const auto& s : segments) {
        md << "- **[" << s.startMs << " ms]** **" << s.speakerIdUtf8 << "**: " << s.textUtf8 << "\n";
    }
    rep.combinedMarkdownUtf8 = md.str();
    return rep;
}

namespace {
constexpr int kImaIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};
constexpr int kImaStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};
} // namespace

bool AudioTimelineSession::EncodeImaAdpcm(
    const std::vector<std::int16_t>& samples,
    std::uint32_t sampleRateHz,
    std::vector<std::uint8_t>& outAdpcmBytes)
{
    outAdpcmBytes.clear();
    if (samples.empty() || sampleRateHz < 8000u) return false;
    // Header (16 bytes): "CUAD" (4) + sampleRate (4) + sampleCount (4) + initPred (2) + initIdx (1) + reserved (1)
    const std::uint32_t n = static_cast<std::uint32_t>(samples.size());
    outAdpcmBytes.reserve(16u + (samples.size() + 1u) / 2u);
    outAdpcmBytes.push_back('C'); outAdpcmBytes.push_back('U');
    outAdpcmBytes.push_back('A'); outAdpcmBytes.push_back('D');
    auto pushU32 = [&](std::uint32_t v) {
        outAdpcmBytes.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        outAdpcmBytes.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        outAdpcmBytes.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        outAdpcmBytes.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    pushU32(sampleRateHz);
    pushU32(n);
    int predictor = static_cast<int>(samples[0]);
    int stepIdx = 0;
    outAdpcmBytes.push_back(static_cast<std::uint8_t>(predictor & 0xFF));
    outAdpcmBytes.push_back(static_cast<std::uint8_t>((predictor >> 8) & 0xFF));
    outAdpcmBytes.push_back(static_cast<std::uint8_t>(stepIdx));
    outAdpcmBytes.push_back(0u);

    bool highNibble = false;
    std::uint8_t packed = 0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const int step = kImaStepTable[stepIdx];
        int diff = static_cast<int>(samples[i]) - predictor;
        int code = 0;
        if (diff < 0) { code = 8; diff = -diff; }
        int diffq = step >> 3;
        if (diff >= step) { code |= 4; diff -= step; diffq += step; }
        if (diff >= (step >> 1)) { code |= 2; diff -= (step >> 1); diffq += (step >> 1); }
        if (diff >= (step >> 2)) { code |= 1; diffq += (step >> 2); }
        if (code & 8) predictor -= diffq;
        else predictor += diffq;
        predictor = std::clamp(predictor, -32768, 32767);
        stepIdx = std::clamp(stepIdx + kImaIndexTable[code], 0, 88);

        if (!highNibble) {
            packed = static_cast<std::uint8_t>(code & 0x0F);
            highNibble = true;
        } else {
            packed |= static_cast<std::uint8_t>((code & 0x0F) << 4);
            outAdpcmBytes.push_back(packed);
            packed = 0;
            highNibble = false;
        }
    }
    if (highNibble) outAdpcmBytes.push_back(packed);
    return true;
}

bool AudioTimelineSession::DecodeImaAdpcm(
    const std::uint8_t* adpcmBytes,
    std::size_t size,
    std::vector<std::int16_t>& outSamples,
    std::uint32_t& outSampleRateHz)
{
    outSamples.clear();
    outSampleRateHz = 0;
    if (!adpcmBytes || size < 16u) return false;
    if (adpcmBytes[0] != 'C' || adpcmBytes[1] != 'U' || adpcmBytes[2] != 'A' || adpcmBytes[3] != 'D') return false;
    auto readU32 = [&](std::size_t off) -> std::uint32_t {
        return static_cast<std::uint32_t>(adpcmBytes[off]) |
               (static_cast<std::uint32_t>(adpcmBytes[off + 1]) << 8) |
               (static_cast<std::uint32_t>(adpcmBytes[off + 2]) << 16) |
               (static_cast<std::uint32_t>(adpcmBytes[off + 3]) << 24);
    };
    const std::uint32_t sr = readU32(4);
    const std::uint32_t n = readU32(8);
    if (sr < 8000u || n == 0u) return false;
    const std::size_t needPayload = (static_cast<std::size_t>(n - 1u) + 1u) / 2u;
    if (size < 16u + needPayload) return false;

    int predictor = static_cast<std::int16_t>(
        static_cast<std::uint16_t>(adpcmBytes[12]) |
        (static_cast<std::uint16_t>(adpcmBytes[13]) << 8));
    int stepIdx = std::clamp<int>(adpcmBytes[14], 0, 88);

    outSampleRateHz = sr;
    outSamples.reserve(n);
    outSamples.push_back(static_cast<std::int16_t>(predictor));

    for (std::size_t i = 1; i < n; ++i) {
        const std::size_t byteIdx = 16u + (i - 1u) / 2u;
        const int code = ((i - 1u) % 2u == 0u) ? (adpcmBytes[byteIdx] & 0x0F) : ((adpcmBytes[byteIdx] >> 4) & 0x0F);
        const int step = kImaStepTable[stepIdx];
        int diffq = step >> 3;
        if (code & 4) diffq += step;
        if (code & 2) diffq += (step >> 1);
        if (code & 1) diffq += (step >> 2);
        if (code & 8) predictor -= diffq;
        else predictor += diffq;
        predictor = std::clamp(predictor, -32768, 32767);
        stepIdx = std::clamp(stepIdx + kImaIndexTable[code], 0, 88);
        outSamples.push_back(static_cast<std::int16_t>(predictor));
    }
    return true;
}

void AudioTimelineSession::BindStrokeToRecording(
    std::uint64_t strokeId,
    const std::string& recordingIdUtf8,
    std::uint64_t timestampMs)
{
    std::lock_guard<std::mutex> lk(audioMutex_);
    strokeRecordingMap_[strokeId] = { recordingIdUtf8, timestampMs };
}

bool AudioTimelineSession::LookupStrokeRecording(
    std::uint64_t strokeId,
    std::string& outRecordingIdUtf8,
    std::uint64_t& outTimestampMs) const
{
    std::lock_guard<std::mutex> lk(audioMutex_);
    const auto it = strokeRecordingMap_.find(strokeId);
    if (it == strokeRecordingMap_.end()) return false;
    outRecordingIdUtf8 = it->second.first;
    outTimestampMs = it->second.second;
    return true;
}

} // namespace DocStudio
