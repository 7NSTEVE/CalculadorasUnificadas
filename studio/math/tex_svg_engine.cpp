#include "tex_svg_engine.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace DocStudio::Math {

namespace {

#ifdef _WIN32
std::wstring Utf8ToW(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool RunProcessWithTimeout(const std::wstring& cmdline, uint32_t timeout_ms) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hNul = CreateFileW(
        L"NUL", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | (hNul != INVALID_HANDLE_VALUE ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    if (hNul != INVALID_HANDLE_VALUE) {
        si.hStdInput = hNul;
        si.hStdOutput = hNul;
        si.hStdError = hNul;
    }

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mut(cmdline.begin(), cmdline.end());
    mut.push_back(L'\0');

    // Attach to a Win32 Job Object before resuming so child process trees (e.g. pdftex) never escape
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    const BOOL ok = CreateProcessW(
        nullptr, mut.data(), nullptr, nullptr,
        hNul != INVALID_HANDLE_VALUE ? TRUE : FALSE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
    if (hNul != INVALID_HANDLE_VALUE) {
        CloseHandle(hNul);
    }
    if (!ok) {
        if (job) CloseHandle(job);
        return false;
    }

    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    const DWORD wait_rc = WaitForSingleObject(pi.hProcess, timeout_ms);
    DWORD exit_code = 1;
    if (wait_rc == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exit_code);
    } else {
        if (job) TerminateJobObject(job, 1);
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 250);
    }
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
    return wait_rc == WAIT_OBJECT_0 && exit_code == 0;
}
#endif

uint64_t Fnv1a64(std::string_view sv) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : sv) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string StripDelimiters(std::string_view raw) {
    size_t b = 0, e = raw.size();
    while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
    std::string s(raw.substr(b, e - b));
    if (s.size() >= 4 && s.starts_with("$$") && s.ends_with("$$")) s = s.substr(2, s.size() - 4);
    else if (s.size() >= 4 && s.starts_with("\\[") && s.ends_with("\\]")) s = s.substr(2, s.size() - 4);
    else if (s.size() >= 2 && s.starts_with("$") && s.ends_with("$")) s = s.substr(1, s.size() - 2);
    else if (s.size() >= 4 && s.starts_with("\\(") && s.ends_with("\\)")) s = s.substr(2, s.size() - 4);
    return s;
}

} // namespace

TexSvgEngine& TexSvgEngine::Instance() {
    static TexSvgEngine inst;
    return inst;
}

TexSvgEngine::TexSvgEngine() {
    LocateTexLive();
}

bool TexSvgEngine::IsMathContent(std::string_view text) noexcept {
    if (text.empty()) return false;
    if (text.contains('\\') || text.contains('_') || text.contains('^') || text.contains('$')) {
        return true;
    }
    // Check common UTF-8 mathematical Unicode symbols (Greek/calculus/operators)
    for (const std::string_view sym : { "∫", "∑", "∏", "√", "∞", "∇", "∂", "±", "×", "÷", "≤", "≥", "≠", "≈", "α", "β", "γ", "θ", "π", "ω", "Ω", "Δ" }) {
        if (text.contains(sym)) return true;
    }
    return false;
}

void TexSvgEngine::LocateTexLive() {
    std::lock_guard<std::mutex> lk(mtx_);
    latex_bin_.clear();
    dvisvgm_bin_.clear();
    has_texlive_ = false;

    const std::vector<std::string> latex_cands = {
        "E:/texlive/2024/bin/windows/latex.exe",
        "E:/texlive/bin/windows/latex.exe",
        "C:/texlive/2024/bin/windows/latex.exe"
    };
    const std::vector<std::string> dvi_cands = {
        "E:/texlive/2024/bin/windows/dvisvgm.exe",
        "E:/texlive/bin/windows/dvisvgm.exe",
        "C:/texlive/2024/bin/windows/dvisvgm.exe"
    };

    std::error_code ec;
    for (const auto& c : latex_cands) {
        if (fs::is_regular_file(c, ec)) { latex_bin_ = c; break; }
    }
    for (const auto& c : dvi_cands) {
        if (fs::is_regular_file(c, ec)) { dvisvgm_bin_ = c; break; }
    }
    has_texlive_ = (!latex_bin_.empty() && !dvisvgm_bin_.empty());
}

bool TexSvgEngine::IsTexLiveAvailable() const noexcept {
    std::lock_guard<std::mutex> lk(mtx_);
    return has_texlive_;
}

std::string TexSvgEngine::LatexBinPath() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return latex_bin_;
}

std::string TexSvgEngine::DvisvgmBinPath() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return dvisvgm_bin_;
}

std::string TexSvgEngine::ComputeKey(std::string_view latex, uint8_t r, uint8_t g, uint8_t b) {
    std::string raw(latex);
    raw += "|" + std::to_string(r) + "," + std::to_string(g) + "," + std::to_string(b);
    const uint64_t h1 = Fnv1a64(raw);
    const uint64_t h2 = Fnv1a64(std::string_view(raw.data(), raw.size() / 2u));
    char hex[40]{};
    std::snprintf(hex, sizeof(hex), "%016llx%016llx",
                  static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return std::string(hex);
}

void TexSvgEngine::CachePutLocked(const std::string& key, const std::string& svg) {
    if (auto it = lru_map_.find(key); it != lru_map_.end()) {
        lru_list_.erase(it->second);
        lru_map_.erase(it);
    }
    lru_list_.emplace_front(key, svg);
    lru_map_[key] = lru_list_.begin();
    while (lru_list_.size() > kMaxCacheEntries) {
        const auto& last = lru_list_.back();
        lru_map_.erase(last.first);
        lru_list_.pop_back();
    }
}

TexSvgResult TexSvgEngine::CompileViaTexLive(std::string_view latex_code,
                                             uint8_t r, uint8_t g, uint8_t b,
                                             const std::string& key,
                                             uint32_t timeout_ms) const
{
    TexSvgResult res{};
#ifndef _WIN32
    (void)latex_code; (void)r; (void)g; (void)b; (void)key; (void)timeout_ms;
    res.error_utf8 = "TeX Live Win32 pipeline solo disponible en Windows.";
    return res;
#else
    std::string lbin, dbin;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!has_texlive_) {
            res.error_utf8 = "TeX Live (latex.exe / dvisvgm.exe) no disponible en el sistema.";
            return res;
        }
        lbin = latex_bin_;
        dbin = dvisvgm_bin_;
    }

    const std::string body = StripDelimiters(latex_code);
    if (body.empty()) {
        res.error_utf8 = "Expresion matematica vacia.";
        return res;
    }

    std::error_code ec;
    const fs::path tmp_dir = fs::temp_directory_path(ec) / "cuadernu_tex_svg";
    fs::create_directories(tmp_dir, ec);

    const fs::path tex_p = tmp_dir / (key + ".tex");
    const fs::path dvi_p = tmp_dir / (key + ".dvi");
    const fs::path svg_p = tmp_dir / (key + ".svg");
    const fs::path aux_p = tmp_dir / (key + ".aux");
    const fs::path log_p = tmp_dir / (key + ".log");

    {
        std::ofstream ofs(tex_p, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            res.error_utf8 = "No se pudo crear archivo temporal .tex.";
            return res;
        }
        // Lightweight article preamble avoids loading standalone/preview/xcolor/l3backend-dvips
        // and avoids Ghostscript PostScript interpretation in dvisvgm (5x faster cold start).
        ofs << "\\documentclass{article}\n"
            << "\\pagestyle{empty}\n"
            << "\\usepackage{amsmath,amssymb,amsfonts}\n"
            << "\\begin{document}\n\\[\n" << body << "\n\\]\n\\end{document}\n";
    }

    const uint32_t step_timeout_ms = (timeout_ms >= 2000u && timeout_ms < 12000u) ? 12000u : timeout_ms;

    // Strict sandbox: -no-shell-escape -interaction=nonstopmode
    const std::wstring cmd_latex = L"\"" + Utf8ToW(lbin) +
        L"\" -no-shell-escape -interaction=nonstopmode \"-output-directory=" +
        tmp_dir.wstring() + L"\" \"" + tex_p.wstring() + L"\"";
    const bool latex_ok = RunProcessWithTimeout(cmd_latex, step_timeout_ms);

    if (latex_ok && fs::is_regular_file(dvi_p, ec)) {
        const std::wstring cmd_svg = L"\"" + Utf8ToW(dbin) +
            L"\" --no-fonts --bbox=4pt -o \"" + svg_p.wstring() + L"\" \"" + dvi_p.wstring() + L"\"";
        const bool svg_ok = RunProcessWithTimeout(cmd_svg, step_timeout_ms);
        if (svg_ok && fs::is_regular_file(svg_p, ec)) {
            std::ifstream ifs(svg_p, std::ios::binary);
            std::ostringstream ss;
            ss << ifs.rdbuf();
            std::string svg = ss.str();
            const std::size_t svg_tag = svg.find("<svg ");
            if (svg_tag != std::string::npos) {
                const std::string color_attr =
                    "fill='rgb(" + std::to_string(static_cast<int>(r)) + "," +
                    std::to_string(static_cast<int>(g)) + "," +
                    std::to_string(static_cast<int>(b)) + ")' ";
                svg.insert(svg_tag + 5u, color_attr);
            }
            res.svg_utf8 = std::move(svg);
            res.ok = res.svg_utf8.contains("<svg") && res.svg_utf8.contains("</svg>");
        }
    }

    if (!res.ok && res.error_utf8.empty()) {
        res.error_utf8 = "Compilacion TeX Live -> dvisvgm no produjo SVG valido.";
    }

    // Always clean temporary files (retry once briefly if child handle cleanup is completing)
    auto remove_clean = [&](const fs::path& p) {
        if (!fs::remove(p, ec) && fs::exists(p, ec)) {
            Sleep(25);
            fs::remove(p, ec);
        }
    };
    remove_clean(tex_p);
    remove_clean(dvi_p);
    remove_clean(svg_p);
    remove_clean(aux_p);
    remove_clean(log_p);
    return res;
#endif
}

TexSvgResult TexSvgEngine::RenderSvgSync(std::string_view latex_code,
                                         uint8_t r, uint8_t g, uint8_t b,
                                         uint32_t timeout_ms)
{
    const std::string key = ComputeKey(latex_code, r, g, b);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (auto it = lru_map_.find(key); it != lru_map_.end()) {
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            return TexSvgResult{ true, true, it->second->second, "" };
        }
    }
    TexSvgResult res = CompileViaTexLive(latex_code, r, g, b, key, timeout_ms);
    if (res.ok) {
        std::lock_guard<std::mutex> lk(mtx_);
        CachePutLocked(key, res.svg_utf8);
    }
    return res;
}

void TexSvgEngine::RenderSvgAsync(std::string latex_code,
                                  uint8_t r, uint8_t g, uint8_t b,
                                  std::function<void(TexSvgResult)> on_done,
                                  uint32_t timeout_ms)
{
    const std::string key = ComputeKey(latex_code, r, g, b);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (auto it = lru_map_.find(key); it != lru_map_.end()) {
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            TexSvgResult cached{ true, true, it->second->second, "" };
            if (on_done) on_done(std::move(cached));
            return;
        }
        auto& waiters = in_flight_[key];
        const bool already_running = !waiters.empty();
        waiters.push_back(std::move(on_done));
        if (already_running) return;
    }

    std::thread([this, latex = std::move(latex_code), r, g, b, key, timeout_ms]() {
        TexSvgResult res = CompileViaTexLive(latex, r, g, b, key, timeout_ms);
        std::vector<std::function<void(TexSvgResult)>> cbs;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (res.ok) CachePutLocked(key, res.svg_utf8);
            if (auto it = in_flight_.find(key); it != in_flight_.end()) {
                cbs = std::move(it->second);
                in_flight_.erase(it);
            }
        }
        for (auto& cb : cbs) {
            if (cb) cb(res);
        }
    }).detach();
}

size_t TexSvgEngine::CacheSize() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return lru_list_.size();
}

void TexSvgEngine::ClearCache() {
    std::lock_guard<std::mutex> lk(mtx_);
    lru_list_.clear();
    lru_map_.clear();
}

} // namespace DocStudio::Math
