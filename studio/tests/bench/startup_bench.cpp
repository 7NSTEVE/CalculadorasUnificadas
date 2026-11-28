#include "bench_common.hpp"

#include <filesystem>
#include <vector>

namespace CuadernuBench {

namespace {

bool MeasureSingleStartup(
    const std::filesystem::path& cuadernuExe,
    const std::filesystem::path& profileDir,
    double& outReadyMs,
    ProcessMemMb& outMem)
{
    std::wstring cmd = L"\"" + cuadernuExe.wstring() + L"\" --profile-dir \"" +
        profileDir.wstring() + L"\" --mode canvas";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    const auto t0 = QpcNow();
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        cuadernuExe.parent_path().wstring().c_str(), &si, &pi)) {
        return false;
    }

    WaitForInputIdle(pi.hProcess, 10000);
    HWND hwnd = nullptr;
    while (!hwnd && QpcDeltaMs(t0, QpcNow()) < 10000.0) {
        hwnd = FindVisibleMainWindowForPid(pi.dwProcessId);
        if (!hwnd) Sleep(10);
    }

    bool responsive = false;
    if (hwnd) {
        DWORD_PTR msgRes = 0;
        if (SendMessageTimeoutW(hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &msgRes) != 0) {
            responsive = true;
        }
    }
    const auto t1 = QpcNow();

    if (responsive) {
        outReadyMs = QpcDeltaMs(t0, t1);
        outMem = QueryProcessMemoryMb(pi.hProcess);
    }

    TerminateGracefully(pi.hProcess, pi.dwProcessId, 6000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return responsive;
}

} // namespace

StartupBenchResult RunStartupBench(const std::filesystem::path& cuadernuExe, int warmRuns) {
    StartupBenchResult res{};
    std::error_code ec;
    if (cuadernuExe.empty() || !std::filesystem::exists(cuadernuExe, ec)) {
        res.notes = "CuadernU.exe not found; startup benchmark skipped.";
        return res;
    }

    const std::filesystem::path profDir =
        std::filesystem::temp_directory_path() /
        (L"cuadernu_bench_startup_" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(profDir, ec);
    std::filesystem::create_directories(profDir, ec);

    ProcessMemMb lastMem{};
    double firstMs = 0.0;
    if (MeasureSingleStartup(cuadernuExe, profDir, firstMs, lastMem)) {
        res.measured = true;
        res.firstRunMs = firstMs;
        if (lastMem.valid) {
            res.readyPrivateRamMb = lastMem.privateUsageMb;
            res.readyWorkingSetMb = lastMem.workingSetMb;
        }
    }

    std::vector<double> warm;
    const int n = (warmRuns > 0) ? warmRuns : 3;
    for (int i = 0; i < n; ++i) {
        double ms = 0.0;
        ProcessMemMb m{};
        if (MeasureSingleStartup(cuadernuExe, profDir, ms, m)) {
            warm.push_back(ms);
            if (m.valid) {
                res.readyPrivateRamMb = m.privateUsageMb;
                res.readyWorkingSetMb = m.workingSetMb;
            }
        }
    }
    res.warmRunsMs = ComputeStats(std::move(warm));
    std::filesystem::remove_all(profDir, ec);

    res.notes = "Measured from CreateProcessW to visible main HWND + WaitForInputIdle + WM_NULL round-trip.";
    return res;
}

} // namespace CuadernuBench
