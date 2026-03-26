#include "UiaContext.h"
#include "RecorderEngine.h"
#include "ScriptSerializer.h"
#include "PlaybackEngine.h"
#include "ElementResolver.h"
#include "InputExecutor.h"
#include "WinHelpers.h"
#include "KeyboardUtils.h"

#include <iostream>
#include <fstream>
#include <iomanip>
#include <csignal>
#include <ShellScalingApi.h>
#pragma comment(lib, "Shcore.lib")

static volatile LONG g_stopRecording = 0;

static BOOL WINAPI CtrlHandler(DWORD dwCtrl) {
    if (dwCtrl == CTRL_C_EVENT  || dwCtrl == CTRL_BREAK_EVENT ||
        dwCtrl == CTRL_CLOSE_EVENT) {
        InterlockedExchange(&g_stopRecording, 1);
        return TRUE;
    }
    return FALSE;
}

static void SetupDpiAwareness() {
    HMODULE shcore = LoadLibraryW(L"Shcore.dll");
    if (shcore) {
        using Fn = HRESULT(WINAPI*)(PROCESS_DPI_AWARENESS);
        auto fn = reinterpret_cast<Fn>(GetProcAddress(shcore, "SetProcessDpiAwareness"));
        if (fn) fn(PROCESS_PER_MONITOR_DPI_AWARE);
        else    SetProcessDPIAware();
        FreeLibrary(shcore);
    } else {
        SetProcessDPIAware();
    }
}

static void PrintUsage() {
    std::wcout
        << L"UiControlRecorder v2.2\n\n"
        << L"Usage:\n"
        << L"  UiControlRecorder.exe record  <script>   Record mouse + keyboard to file\n"
        << L"  UiControlRecorder.exe play    <script>   Replay a recorded script\n"
        << L"  UiControlRecorder.exe verify  <script>   Dry-run: resolve without clicking\n\n"
        << L"Recording:\n"
        << L"  Press F8 or Ctrl+C to stop and save.\n"
        << L"  Records: left-click, right-click, double-click, scroll up/down,\n"
        << L"           key presses, key combos (Ctrl+X etc), typed text.\n"
        << L"  Consecutive typeable characters are batched into a single TypeText step.\n"
        << L"  F8 is the stop key and is NOT recorded.\n\n"
        << L"Playback resolution order per mouse step:\n"
        << L"  1. UIA InvokePattern  (buttons, menu items)\n"
        << L"  2. xPath / UIA identity\n"
        << L"  3. Window-relative geometry + UIA check\n"
        << L"  4. OpenCV template match  (needs USE_OPENCV_FALLBACK)\n"
        << L"  5. Window-relative recorded point\n\n"
        << L"Keyboard replay:\n"
        << L"  TypeText  -> SendInput KEYEVENTF_UNICODE per character\n"
        << L"  KeyDown   -> SendInput VK down+up\n"
        << L"  KeyCombo  -> press modifiers, press key, release all\n"
        << L"  Focus is restored to the recorded target window before injection.\n";
}

static void WriteResultsToLog(const std::vector<ValidationResult>& results,
                               const std::wstring& scriptPath,
                               bool dryRun) {
    const auto logDir  = JoinPath(GetExeDirectory(), L"logs");
    CreateDirectoryRecursive(logDir);
    const auto logPath = JoinPath(logDir, L"playback_results.txt");
    std::ofstream out(logPath, std::ios::app);
    out << WstrToUtf8(
        L"=== " + std::wstring(dryRun ? L"Verify" : L"Playback") +
        L"  [" + GetTimestampString() + L"]  " + scriptPath + L" ===\n");
    int pass = 0, fail = 0;
    for (size_t i = 0; i < results.size(); ++i) {
        results[i].ok ? ++pass : ++fail;
        out << WstrToUtf8(
            L"  Step " + std::to_wstring(i+1) + L": " +
            (results[i].ok ? L"PASS" : L"FAIL") + L" - " + results[i].message +
            (results[i].strategy.empty() ? L"" : (L" [strategy=" + results[i].strategy +
            L", confidence=" + DoubleToWstr(results[i].confidence) + L"]")) + L"\n");
    }
    out << WstrToUtf8(L"  Summary: " + std::to_wstring(pass) + L" passed, " +
        std::to_wstring(fail) + L" failed\n\n");
}

static int ModeRecord(UiaContext& uia, const std::wstring& scriptPath) {
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    auto exeDir = GetExeDirectory();
    CreateDirectoryRecursive(JoinPath(exeDir, L"logs"));
    CreateDirectoryRecursive(JoinPath(exeDir, L"screenshots\\window"));
    CreateDirectoryRecursive(JoinPath(exeDir, L"screenshots\\element"));

    RecorderEngine recorder(uia);
    if (!recorder.Start()) {
        std::wcerr << L"[ERROR] Cannot install mouse hook.\n"
                   << L"        Run at the same or higher integrity level as the target app.\n";
        return 3;
    }

    std::wcout << L"[INFO] Warming up (1 s)...\n";
    SleepMs(1000);
    std::wcout << L"[INFO] Recording mouse + keyboard. Press F8 or Ctrl+C to stop.\n\n";

    bool stopRequested = false;
    int  lastCount     = -1;

    while (recorder.IsRecording()) {
        if ((GetAsyncKeyState(VK_F8) & 1) || InterlockedExchangeAdd(&g_stopRecording, 0))
            stopRequested = true;

        if (stopRequested && !recorder.IsProcessingClick()) {
            recorder.Stop();
            break;
        }

        const int count = static_cast<int>(recorder.Steps().size());
        if (count != lastCount) {
            std::wcout << L"\r[REC] Steps: " << count
                       << (stopRequested ? L"  (finishing...)   " : L"          ")
                       << std::flush;
            lastCount = count;
        }

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        SleepMs(15);
    }

    std::wcout << L"\n[INFO] Stopped. " << recorder.Steps().size() << L" step(s) captured.\n";

    if (!ScriptSerializer::Save(scriptPath, recorder.Steps())) {
        std::wcerr << L"[ERROR] Could not save script: " << scriptPath << L"\n";
        return 4;
    }
    std::wcout << L"[INFO] Saved to: " << scriptPath << L"\n";
    return 0;
}

static int ModePlay(UiaContext& uia, const std::wstring& scriptPath, bool dryRun) {
    std::vector<Step> steps;
    if (!ScriptSerializer::Load(scriptPath, steps)) {
        std::wcerr << L"[ERROR] Cannot load script: " << scriptPath << L"\n";
        return 5;
    }
    std::wcout << L"[INFO] Loaded " << steps.size() << L" step(s) from " << scriptPath << L"\n";
    if (dryRun) std::wcout << L"[INFO] Verify mode — no clicks/keys will be fired.\n";
    std::wcout << L"\n";

    ElementResolver resolver(uia);
    InputExecutor   input;
    std::vector<ValidationResult> results;
    results.reserve(steps.size());

    auto isKeyboard = [](const Step& s) {
        return s.type == ActionType::KeyDown  || s.type == ActionType::KeyUp  ||
               s.type == ActionType::TypeText || s.type == ActionType::KeyCombo;
    };

    if (dryRun) {
        for (size_t i = 0; i < steps.size(); ++i) {
            ValidationResult vr{};
            if (isKeyboard(steps[i])) {
                // Keyboard steps always "resolve" — nothing to look up
                vr.ok         = true;
                vr.strategy   = L"DirectInput";
                vr.confidence = 0.99;
                if (steps[i].type == ActionType::TypeText)
                    vr.message = L"TypeText: \"" + steps[i].key.text.substr(0,40) + L"\"";
                else if (steps[i].type == ActionType::KeyCombo)
                    vr.message = L"KeyCombo: " + ModifiersToString(steps[i].key.modifiers) +
                                 L"+" + VkToName(steps[i].key.vkCode);
                else
                    vr.message = L"Key: " + VkToName(steps[i].key.vkCode);
            } else {
                HWND hwnd{};
                if (!resolver.FindWindow(steps[i].target, hwnd)) {
                    vr.message = L"Window not found: " + steps[i].target.windowTitle;
                } else {
                    auto rr = resolver.ResolveClickPointDetailed(steps[i].target, hwnd);
                    if (rr.ok) {
                        vr.ok       = true;
                        vr.strategy = rr.strategy;
                        vr.confidence = rr.confidence;
                        vr.message  = L"Resolved to (" + std::to_wstring(rr.point.x) +
                                      L"," + std::to_wstring(rr.point.y) + L") via " + rr.strategy;
                    } else {
                        vr.message = rr.detail.empty() ? L"All resolution strategies failed" : rr.detail;
                    }
                }
            }
            std::wcout << L"  Step " << std::setw(3) << (i+1)
                       << L": " << (vr.ok ? L"OK  " : L"FAIL")
                       << L" - " << vr.message
                       << (vr.strategy.empty() ? L"" :
                           (L" [confidence=" + DoubleToWstr(vr.confidence) + L"]"))
                       << L"\n";
            results.push_back(vr);
        }
    } else {
        std::wcout << L"[INFO] Playback started at " << GetTimestampString() << L"\n\n";
        PlaybackEngine playback(resolver, input);
        results = playback.ExecuteAll(steps);
        for (size_t i = 0; i < results.size(); ++i) {
            std::wcout << L"  Step " << std::setw(3) << (i+1)
                       << L": " << (results[i].ok ? L"PASS" : L"FAIL")
                       << L" - " << results[i].message
                       << (results[i].strategy.empty() ? L"" :
                           (L" [confidence=" + DoubleToWstr(results[i].confidence) + L"]"))
                       << L"\n";
        }
    }

    int pass = 0, fail = 0;
    for (auto& r : results) r.ok ? ++pass : ++fail;
    std::wcout << L"\n[SUMMARY] " << pass << L"/" << (pass+fail)
               << L" steps " << (dryRun ? L"resolved" : L"passed") << L"\n";
    WriteResultsToLog(results, scriptPath, dryRun);
    std::wcout << L"[INFO] Log: " << JoinPath(GetExeDirectory(), L"logs\\playback_results.txt") << L"\n";
    return (fail == 0) ? 0 : 6;
}

int wmain(int argc, wchar_t* argv[]) {
    SetupDpiAwareness();
    if (argc < 3) { PrintUsage(); return 1; }

    const std::wstring mode       = argv[1];
    const std::wstring scriptPath = argv[2];

    if (mode == L"help" || mode == L"--help") { PrintUsage(); return 0; }

    UiaContext uia;
    if (!uia.Init()) {
        std::wcerr << L"[ERROR] Failed to initialize COM/UIA.\n";
        return 2;
    }

    if (mode == L"record") return ModeRecord(uia, scriptPath);
    if (mode == L"play")   return ModePlay(uia, scriptPath, false);
    if (mode == L"verify") return ModePlay(uia, scriptPath, true);

    std::wcerr << L"[ERROR] Unknown mode: " << mode << L"\n\n";
    PrintUsage();
    return 1;
}
