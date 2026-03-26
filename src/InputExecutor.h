#pragma once
#include "Model.h"
#include <windows.h>

class InputExecutor {
public:
    // Mouse actions
    bool LeftClickAt(POINT pt, HWND hwndFallback = nullptr) const;
    bool RightClickAt(POINT pt, HWND hwndFallback = nullptr) const;
    bool DoubleClickAt(POINT pt, HWND hwndFallback = nullptr) const;

    bool MouseWheelAt(POINT pt, int wheelDelta, HWND hwndFallback = nullptr) const;
    bool ScrollUpAt(POINT pt, HWND hwndFallback = nullptr) const;
    bool ScrollDownAt(POINT pt, HWND hwndFallback = nullptr) const;

    // Keyboard actions — use KeyPayload from Model.h
    bool ExecuteKeyDown(const KeyPayload& kp) const;
    bool ExecuteKeyUp(const KeyPayload& kp) const;
    bool ExecuteTypeText(const KeyPayload& kp) const;
    bool ExecuteKeyCombo(const KeyPayload& kp) const;

    // Unified dispatcher for any Step
    bool ExecuteKeyStep(const Step& step) const;
};
