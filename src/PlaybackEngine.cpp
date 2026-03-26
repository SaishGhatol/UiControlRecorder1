#include "PlaybackEngine.h"
#include "WinHelpers.h"
#include "KeyboardUtils.h"

#include <fstream>
#include <functional>

namespace {

void AppendAudit(const std::wstring& line) {
    const auto logsDir = JoinPath(GetExeDirectory(), L"logs");
    CreateDirectoryRecursive(logsDir);
    const auto path = JoinPath(logsDir, L"playback_audit.log");
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) return;
    out << WstrToUtf8(GetTimestampString() + L" | " + line + L"\n");
}

bool IsKeyboardAction(ActionType t) {
    return t == ActionType::KeyDown  || t == ActionType::KeyUp   ||
           t == ActionType::TypeText || t == ActionType::KeyCombo;
}

std::wstring ActionName(ActionType t) {
    switch (t) {
    case ActionType::LeftClick:   return L"LeftClick";
    case ActionType::RightClick:  return L"RightClick";
    case ActionType::DoubleClick: return L"DoubleClick";
    case ActionType::ScrollUp:    return L"ScrollUp";
    case ActionType::ScrollDown:  return L"ScrollDown";
    case ActionType::KeyDown:     return L"KeyDown";
    case ActionType::KeyUp:       return L"KeyUp";
    case ActionType::TypeText:    return L"TypeText";
    case ActionType::KeyCombo:    return L"KeyCombo";
    default:                      return L"Unknown";
    }
}


bool ExecuteWithRetry(int maxRetries, const std::function<bool(int)>& fn) {
    for (int attempt = 0; attempt < maxRetries; ++attempt) {
        if (fn(attempt)) return true;
    }
    return false;
}

} // namespace

PlaybackEngine::PlaybackEngine(ElementResolver& resolver, InputExecutor& input)
    : resolver_(resolver), input_(input) {}

// ---------------------------------------------------------------------------
ValidationResult PlaybackEngine::Execute(const Step& step) const {
    ValidationResult vr{};
    const std::wstring actName = ActionName(step.type);

    // =====================================================================
    // KEYBOARD ACTIONS — no window focus enforcement needed; just inject
    // =====================================================================
    if (IsKeyboardAction(step.type)) {
        // Optionally bring the target window to front if we recorded one
        if (!step.target.windowTitle.empty() || !step.target.windowClass.empty()) {
            HWND hwnd{};
            if (resolver_.FindWindow(step.target, hwnd) && hwnd) {
                BringWindowToFront(hwnd);
                SleepMs(80);
            }
        }

        const bool ok = input_.ExecuteKeyStep(step);

        if (ok) {
            vr.ok         = true;
            vr.strategy   = L"DirectInput";
            vr.confidence = 0.99;
            if (step.type == ActionType::TypeText) {
                vr.message = L"TypeText: \"" + step.key.text.substr(0, 40) +
                             (step.key.text.size() > 40 ? L"..." : L"") + L"\"";
            } else if (step.type == ActionType::KeyCombo) {
                vr.message = L"KeyCombo: " + ModifiersToString(step.key.modifiers) +
                             L"+" + VkToName(step.key.vkCode);
            } else {
                vr.message = actName + L": " + VkToName(step.key.vkCode);
            }
            AppendAudit(L"PASS | action=" + actName + L" | key=" +
                        VkToName(step.key.vkCode) + L" | strategy=DirectInput");
        } else {
            vr.message = actName + L" injection failed for VK=" + VkToName(step.key.vkCode);
            AppendAudit(L"FAIL | action=" + actName + L" | key=" + VkToName(step.key.vkCode));
        }
        return vr;
    }

    // =====================================================================
    // MOUSE ACTIONS
    // =====================================================================
    const bool isScrollUp   = (step.type == ActionType::ScrollUp);
    const bool isScrollDown = (step.type == ActionType::ScrollDown);
    const bool isDoubleClick= (step.type == ActionType::DoubleClick);
    const bool isRightClick = (step.type == ActionType::RightClick);

    static const DWORD kDelays[] = { 0, 250, 500, 800, 1200 };
    static constexpr double kConfidenceThreshold = 0.60;

    HWND cachedHwnd{};
    RECT expectedWindowRect{};

    for (int attempt = 0; attempt < 5; ++attempt) {
        if (kDelays[attempt]) SleepMs(kDelays[attempt]);

        if (!cachedHwnd || !IsWindow(cachedHwnd)) {
            if (!resolver_.FindWindow(step.target, cachedHwnd)) {
                vr.message = L"Window not found: " + step.target.windowTitle;
                AppendAudit(L"FAIL | window not found | title=" + step.target.windowTitle);
                continue;
            }
            GetWindowRect(cachedHwnd, &expectedWindowRect);
        }

        if (!BringWindowToFront(cachedHwnd)) {
            vr.message = L"Could not bring window to front";
            AppendAudit(L"FAIL | could not bring window to front");
            continue;
        }

        WaitForStableRect(cachedHwnd, expectedWindowRect, 200, 8);
        SleepMs(180);

        // UIA pattern first (clicks only)
        if (!isScrollUp && !isScrollDown) {
            if (resolver_.TryActivate(step.target, cachedHwnd)) {
                vr.ok = true;
                vr.strategy   = L"UIA pattern";
                vr.confidence = 0.99;
                vr.message    = actName + L" via UIA [attempt " +
                                std::to_wstring(attempt + 1) + L"]";
                AppendAudit(L"PASS | action=" + actName + L" | strategy=UIA");
                return vr;
            }
        }

        auto rr = resolver_.ResolveClickPointDetailed(step.target, cachedHwnd);
        if (!rr.ok || (!isScrollUp && !isScrollDown && rr.confidence < kConfidenceThreshold)) {
            SleepMs(180);
            rr = resolver_.ResolveClickPointDetailed(step.target, cachedHwnd);
            if ((!rr.ok || rr.confidence < kConfidenceThreshold) && !step.target.windowImagePath.empty()) {
                SleepMs(220);
                rr = resolver_.ResolveClickPointDetailed(step.target, cachedHwnd);
            }
        }

        // Relative-point fallback for scroll
        if (!rr.ok && (isScrollUp || isScrollDown)) {
            RECT wr{};
            if (GetWindowRect(cachedHwnd, &wr)) {
                rr.ok         = true;
                rr.point.x    = wr.left + step.windowRelativePt.x;
                rr.point.y    = wr.top  + step.windowRelativePt.y;
                rr.strategy   = L"RelativeFallback";
                rr.confidence = 0.6;
            }
        }

        if (!rr.ok) {
            vr.message = L"Resolution failed";
            AppendAudit(L"FAIL | resolution failed");
            continue;
        }

        vr.strategy   = rr.strategy;
        vr.confidence = rr.confidence;

        if (rr.confidence < kConfidenceThreshold && !isScrollUp && !isScrollDown) {
            vr.message = L"Confidence too low (" + DoubleToWstr(rr.confidence) + L")";
            AppendAudit(L"FAIL | confidence low=" + DoubleToWstr(rr.confidence));
            continue;
        }

        RECT currentWindowRect{};
        GetWindowRect(cachedHwnd, &currentWindowRect);
        if (!IsPointInsideRect(currentWindowRect, rr.point)) {
            vr.message = L"Point outside window";
            AppendAudit(L"FAIL | point outside window");
            continue;
        }
        if (!IsTopLevelWindowAtPoint(cachedHwnd, rr.point)) {
            vr.message = L"Point occluded";
            AppendAudit(L"FAIL | occluded");
            continue;
        }

        bool injected = false;
        if (isScrollUp || isScrollDown) {
            int delta = step.wheelDelta != 0
                      ? step.wheelDelta
                      : (isScrollUp ? +WHEEL_DELTA : -WHEEL_DELTA);
            injected = input_.MouseWheelAt(rr.point, delta, cachedHwnd);
            SleepMs(180);
        } else {
            injected = isDoubleClick
                       ? input_.DoubleClickAt(rr.point, cachedHwnd)
                       : (isRightClick
                          ? input_.RightClickAt(rr.point, cachedHwnd)
                          : input_.LeftClickAt (rr.point, cachedHwnd));
            SleepMs(isDoubleClick ? 120 : 80);
        }

        if (injected) {
            vr.ok      = true;
            vr.message = actName + L" OK at (" +
                         std::to_wstring(rr.point.x) + L"," +
                         std::to_wstring(rr.point.y) + L")";
            vr.confidence = rr.confidence;
            AppendAudit(L"PASS | action=" + actName +
                        L" | strategy=" + rr.strategy +
                        L" | confidence=" + DoubleToWstr(rr.confidence) +
                        L" | pt=(" + std::to_wstring(rr.point.x) + L"," +
                        std::to_wstring(rr.point.y) + L")");
            return vr;
        }

        AppendAudit(L"FAIL | injection failed at attempt " + std::to_wstring(attempt+1));
    }

    vr.ok = false;
    if (vr.message.empty()) vr.message = actName + L" failed after 5 attempts";
    return vr;
}

std::vector<ValidationResult>
PlaybackEngine::ExecuteAll(const std::vector<Step>& steps) const {
    std::vector<ValidationResult> results;
    results.reserve(steps.size());
    for (const auto& step : steps) {
        results.push_back(Execute(step));
        // Shorter inter-step delay for keyboard actions
        SleepMs(IsKeyboardAction(step.type) ? 50 : 300);
    }
    return results;
}
