#include "../app/studio_tutor_panel.hpp"
#include "../engine/ui/vitral_ui_kit.hpp"
#include "../engine/ui/vitral_uia_provider.hpp"
#include "../media/webview2_html_host.hpp"

#include <windows.h>
#include <objbase.h>
#include <tlhelp32.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

std::size_t CountChildWebViewProcesses(DWORD parentPid) {
    std::size_t count = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ParentProcessID == parentPid &&
                _wcsicmp(pe.szExeFile, L"msedgewebview2.exe") == 0) {
                ++count;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return count;
}

} // namespace

int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // 1. Verify CuadernU.exe binary has ZERO WebView2 static loader / EmbeddedBrowserWebView imports
    if (argc > 1 && fs::exists(argv[1])) {
        std::ifstream ifs(argv[1], std::ios::binary);
        std::string bin((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        Check(bin.size() > 100000u, "CuadernU.exe binary readable (" + std::to_string(bin.size()) + " bytes)");
        Check(bin.find("WebView2Loader.dll") == std::string::npos,
              "CuadernU.exe contains ZERO references to WebView2Loader.dll");
        Check(bin.find("EmbeddedBrowserWebView.dll") == std::string::npos,
              "CuadernU.exe contains ZERO references to EmbeddedBrowserWebView.dll");
        Check(bin.find("CreateCoreWebView2Environment") == std::string::npos,
              "CuadernU.exe contains ZERO references to CreateCoreWebView2Environment");
    } else {
        Check(false, "Expected path to CuadernU.exe in argv[1]");
    }

    // 2. Verify live IRawElementProviderFragmentRoot + IRawElementProviderFragment navigation & hit-testing
    {
        CuadernU::Core::PuenteParidadAgente bridge;
        Vitral::Ui::VitralShell shell(bridge);
        shell.Layout(1440.0f, 900.0f);

        auto* rootProv = new Vitral::Ui::VitralUiaNodeProvider(&shell, shell.Root(), nullptr, nullptr);
        IRawElementProviderFragmentRoot* fragRoot = nullptr;
        Check(SUCCEEDED(rootProv->QueryInterface(__uuidof(IRawElementProviderFragmentRoot), reinterpret_cast<void**>(&fragRoot))) && fragRoot != nullptr,
              "VitralUiaNodeProvider root implements IRawElementProviderFragmentRoot");

        // Walk first-child and next-sibling chains via UIA Fragment navigation
        IRawElementProviderFragment* firstChild = nullptr;
        Check(SUCCEEDED(rootProv->Navigate(NavigateDirection_FirstChild, &firstChild)) && firstChild != nullptr,
              "UIA Navigate(FirstChild) resolves first child surface");

        std::size_t topLevelSibs = 0;
        IRawElementProviderFragment* cur = firstChild;
        while (cur) {
            ++topLevelSibs;
            SAFEARRAY* rid = nullptr;
            Check(SUCCEEDED(cur->GetRuntimeId(&rid)) && rid != nullptr, "UIA Fragment exposes valid RuntimeId");
            if (rid) SafeArrayDestroy(rid);
            UiaRect rect{};
            Check(SUCCEEDED(cur->get_BoundingRectangle(&rect)), "UIA Fragment exposes BoundingRectangle");
            IRawElementProviderFragment* parent = nullptr;
            Check(SUCCEEDED(cur->Navigate(NavigateDirection_Parent, &parent)) && parent != nullptr,
                  "UIA Fragment Navigate(Parent) returns parent");
            if (parent) parent->Release();

            IRawElementProviderFragment* next = nullptr;
            cur->Navigate(NavigateDirection_NextSibling, &next);
            cur->Release();
            cur = next;
        }
        Check(topLevelSibs >= 5u, "UIA FragmentRoot enumerates all top-level Vitral chrome/surfaces (" + std::to_string(topLevelSibs) + ")");

        if (fragRoot) {
            IRawElementProviderFragment* hit = nullptr;
            Check(SUCCEEDED(fragRoot->ElementProviderFromPoint(720.0, 450.0, &hit)) && hit != nullptr,
                  "UIA FragmentRoot::ElementProviderFromPoint resolves canvas hit");
            if (hit) hit->Release();

            IRawElementProviderFragment* focused = nullptr;
            Check(SUCCEEDED(fragRoot->GetFocus(&focused)) && focused != nullptr,
                  "UIA FragmentRoot::GetFocus returns active editor canvas");
            if (focused) focused->Release();
            fragRoot->Release();
        }
        rootProv->Release();
    }

    // 3. Verify StudioTutorPanel runs 100% natively on Vitral 3D PBR with ZERO WebView2 processes
    {
        DocStudio::Tutor::StudioTutorPanel panel;
        UiGlass::GlassSettings gs{};
        gs.mode = UiGlass::AppearanceMode::Light;
        std::string err;
        const bool opened = panel.OpenOrFocus(nullptr, gs, nullptr, nullptr, nullptr, &err, true /*backgroundStealth*/);
        Check(opened && panel.IsOpen() && panel.IsWebReady(),
              "Native Vitral 3D StudioTutorPanel opens cleanly without WebView2 (" + err + ")");

        const fs::path tmpPng = fs::temp_directory_path() / "cuadernu_native_tutor3d_verify.png";
        std::error_code ec;
        fs::remove(tmpPng, ec);

        // Switch physics families natively via SendActionToWeb (now native D3D11 PBR)
        panel.SendActionToWeb("SET_SCENE", R"({"modelo":"gauss"})");
        Check(panel.CaptureWebViewPng(tmpPng.wstring(), 2000), "Native Vitral 3D Tutor captures PNG snapshot");
        Check(fs::exists(tmpPng) && fs::file_size(tmpPng) > 1024u,
              "Captured native Vitral 3D PNG is non-empty (" + std::to_string(fs::exists(tmpPng) ? fs::file_size(tmpPng) : 0u) + " bytes)");

        std::ifstream pfs(tmpPng, std::ios::binary);
        unsigned char sig[4]{};
        pfs.read(reinterpret_cast<char*>(sig), 4);
        Check(sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G',
              "Captured native Vitral 3D file has valid PNG header");

        Check(CountChildWebViewProcesses(GetCurrentProcessId()) == 0u,
              "ZERO msedgewebview2.exe child processes spawned by Native Tutor Panel");

        panel.Close();
        fs::remove(tmpPng, ec);
    }

    // 4. Launch CuadernU.exe --calc-panel --smoke-test --screenshot-out and verify live 4-Casio panel PNG + 0 WebView2
    if (argc > 1 && fs::exists(argv[1])) {
        const fs::path shotPng = fs::temp_directory_path() / "cuadernu_calc_panel_live_verify.png";
        std::error_code ec;
        fs::remove(shotPng, ec);
        std::wstring cmd = L"\"" + fs::path(argv[1]).wstring() +
            L"\" --calc-panel --smoke-test --no-profile-write --screenshot-out \"" + shotPng.wstring() + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        const BOOL launched = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
        Check(launched != FALSE, "CuadernU.exe --calc-panel launched cleanly");
        if (launched) {
            const DWORD wr = WaitForSingleObject(pi.hProcess, 20000);
            DWORD code = 999;
            if (wr == WAIT_OBJECT_0) {
                GetExitCodeProcess(pi.hProcess, &code);
            } else {
                TerminateProcess(pi.hProcess, 1);
            }
            Check(wr == WAIT_OBJECT_0 && code == 0, "CuadernU.exe --calc-panel exited cleanly with code 0");
            Check(CountChildWebViewProcesses(pi.dwProcessId) == 0u, "CuadernU.exe --calc-panel spawned 0 msedgewebview2.exe processes");
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            Check(fs::exists(shotPng) && fs::file_size(shotPng) > 4096u,
                  "CuadernU.exe --calc-panel produced valid PNG screenshot");
            fs::remove(shotPng, ec);
        }
    }

    CoUninitialize();

    if (g_failures == 0) {
        std::cout << "[PASS] ZeroWebViewAndLiveUiaTest: CuadernU.exe has 0 WebView2 imports, IRawElementProviderFragmentRoot tree verified, and Native Vitral 3D Tutor rendered PNG with 0 browser processes.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] ZeroWebViewAndLiveUiaTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
