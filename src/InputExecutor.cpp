#include "InputExecutor.h"
#include "WinHelpers.h"
#include "KeyboardUtils.h"

namespace {

    bool ToClientPoint(HWND hwnd, POINT screenPt, POINT& outClientPt) {
        outClientPt = screenPt;
        return ScreenToClient(hwnd, &outClientPt) != FALSE;
    }

    bool PrepareMouseTarget(POINT pt, HWND hwndFallback, HWND& outTarget) {
        outTarget = nullptr;
        if (hwndFallback && IsWindow(hwndFallback)) {
            BringWindowToFront(hwndFallback);
            SleepMs(90);
        }
        if (!SetCursorPos(pt.x, pt.y)) return false;
        SleepMs(55);
        outTarget = WindowFromPoint(pt);
        if (!outTarget) outTarget = hwndFallback;
        return outTarget != nullptr;
    }

    bool SendMouseInputSequence(INPUT* inputs, UINT count) {
        if (!inputs || count == 0) return false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            const UINT sent = SendInput(count, inputs, sizeof(INPUT));
            if (sent == count) return true;
            SleepMs(30 + attempt * 25);
        }
        return false;
    }

    bool MouseClickAt(POINT pt, DWORD downFlag, DWORD upFlag, HWND hwndFallback) {
        HWND target = nullptr;
        if (!PrepareMouseTarget(pt, hwndFallback, target)) return false;

        INPUT inputs[2]{};
        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = downFlag;
        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = upFlag;

        if (SendMouseInputSequence(inputs, 2)) {
            SleepMs(45);
            return true;
        }

        POINT clientPt{};
        if (!ToClientPoint(target, pt, clientPt)) return false;

        const LPARAM lParam = MAKELPARAM(clientPt.x, clientPt.y);
        const UINT downMsg   = (downFlag == MOUSEEVENTF_LEFTDOWN) ? WM_LBUTTONDOWN : WM_RBUTTONDOWN;
        const UINT upMsg     = (upFlag   == MOUSEEVENTF_LEFTUP)   ? WM_LBUTTONUP   : WM_RBUTTONUP;
        const WPARAM keyState= (downFlag == MOUSEEVENTF_LEFTDOWN) ? MK_LBUTTON      : MK_RBUTTON;

        PostMessage(target, WM_MOUSEMOVE, 0, lParam);
        SleepMs(20);
        PostMessage(target, downMsg, keyState, lParam);
        SleepMs(45);
        PostMessage(target, upMsg, 0, lParam);
        return true;
    }

    bool MouseDoubleClickAt(POINT pt, HWND hwndFallback) {
        HWND target = nullptr;
        if (!PrepareMouseTarget(pt, hwndFallback, target)) return false;

        INPUT inputs[4]{};
        for (int i = 0; i < 4; ++i) inputs[i].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        inputs[2].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        inputs[3].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        if (SendMouseInputSequence(inputs, 4)) {
            SleepMs(65);
            return true;
        }

        POINT clientPt{};
        if (!ToClientPoint(target, pt, clientPt)) return false;

        const LPARAM lParam = MAKELPARAM(clientPt.x, clientPt.y);
        PostMessage(target, WM_MOUSEMOVE, 0, lParam);
        SleepMs(20);
        PostMessage(target, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        SleepMs(30);
        PostMessage(target, WM_LBUTTONUP, 0, lParam);

        UINT betweenMs = GetDoubleClickTime() / 3;
        if (betweenMs < 50)  betweenMs = 50;
        if (betweenMs > 170) betweenMs = 170;
        SleepMs(betweenMs);

        PostMessage(target, WM_LBUTTONDBLCLK, MK_LBUTTON, lParam);
        SleepMs(30);
        PostMessage(target, WM_LBUTTONUP, 0, lParam);
        return true;
    }

    bool MouseWheelAtImpl(POINT pt, int wheelDelta, HWND hwndFallback) {
        HWND target = nullptr;
        if (!PrepareMouseTarget(pt, hwndFallback, target)) return false;

        INPUT in{};
        in.type          = INPUT_MOUSE;
        in.mi.dwFlags    = MOUSEEVENTF_WHEEL;
        in.mi.mouseData  = static_cast<DWORD>(wheelDelta);

        if (SendMouseInputSequence(&in, 1)) {
            SleepMs(50);
            return true;
        }

        POINT clientPt{};
        if (!ToClientPoint(target, pt, clientPt)) return false;

        const LPARAM lParam = MAKELPARAM(clientPt.x, clientPt.y);
        PostMessage(target, WM_MOUSEMOVE, 0, lParam);
        SleepMs(20);
        PostMessage(target, WM_MOUSEWHEEL, MAKEWPARAM(0, wheelDelta), lParam);
        return true;
    }

} // namespace

// Mouse
bool InputExecutor::LeftClickAt(POINT pt, HWND h) const  { return MouseClickAt(pt, MOUSEEVENTF_LEFTDOWN,  MOUSEEVENTF_LEFTUP,  h); }
bool InputExecutor::RightClickAt(POINT pt, HWND h) const { return MouseClickAt(pt, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP, h); }
bool InputExecutor::DoubleClickAt(POINT pt, HWND h) const{ return MouseDoubleClickAt(pt, h); }
bool InputExecutor::MouseWheelAt(POINT pt, int d, HWND h) const { return MouseWheelAtImpl(pt, d, h); }
bool InputExecutor::ScrollUpAt(POINT pt, HWND h) const   { return MouseWheelAtImpl(pt, +WHEEL_DELTA, h); }
bool InputExecutor::ScrollDownAt(POINT pt, HWND h) const { return MouseWheelAtImpl(pt, -WHEEL_DELTA, h); }

// Keyboard
bool InputExecutor::ExecuteKeyDown(const KeyPayload& kp) const {
    if (!kp.vkCode) return false;
    const WORD sc = kp.scanCode ? kp.scanCode
                                : static_cast<WORD>(MapVirtualKeyW(kp.vkCode, MAPVK_VK_TO_VSC));
    INPUT in{};
    in.type       = INPUT_KEYBOARD;
    in.ki.wVk     = kp.vkCode;
    in.ki.wScan   = sc;
    in.ki.dwFlags = (kp.extended ? KEYEVENTF_EXTENDEDKEY : 0)
                  | (kp.isKeyUp  ? KEYEVENTF_KEYUP        : 0);
    const bool ok = (SendInput(1, &in, sizeof(INPUT)) == 1);
    if (kp.postDelayMs) SleepMs(kp.postDelayMs);
    return ok;
}

bool InputExecutor::ExecuteKeyUp(const KeyPayload& kp) const {
    KeyPayload up = kp;
    up.isKeyUp = true;
    return ExecuteKeyDown(up);
}

bool InputExecutor::ExecuteTypeText(const KeyPayload& kp) const {
    const bool ok = InjectText(kp.text, kp.postDelayMs);
    return ok;
}

bool InputExecutor::ExecuteKeyCombo(const KeyPayload& kp) const {
    const bool ok = InjectKeyCombo(kp.modifiers, kp.vkCode, kp.extended);
    if (kp.postDelayMs) SleepMs(kp.postDelayMs);
    return ok;
}

bool InputExecutor::ExecuteKeyStep(const Step& step) const {
    switch (step.type) {
    case ActionType::KeyDown:   return ExecuteKeyDown(step.key);
    case ActionType::KeyUp:     return ExecuteKeyUp(step.key);
    case ActionType::TypeText:  return ExecuteTypeText(step.key);
    case ActionType::KeyCombo:  return ExecuteKeyCombo(step.key);
    default:                    return false;
    }
}
