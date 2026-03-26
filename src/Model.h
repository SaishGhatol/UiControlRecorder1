#pragma once
#include <string>
#include <vector>
#include <windows.h>

enum class ActionType {
    LeftClick,
    RightClick,
    DoubleClick,
    ScrollUp,
    ScrollDown,
    KeyDown,        // individual key press+release
    KeyUp,          // raw key-up (for held keys)
    TypeText,       // cooked Unicode string (fastest for plain text)
    KeyCombo,       // modifier+key chord, e.g. Ctrl+C
};

// ---------------------------------------------------------------------------
// Keyboard-specific payload carried by a Step when type is a keyboard action.
// ---------------------------------------------------------------------------
struct KeyPayload {
    WORD  vkCode      = 0;       // Virtual-key code (VK_*)
    WORD  scanCode    = 0;       // Hardware scan code (0 = auto-compute)
    bool  extended    = false;   // KEYEVENTF_EXTENDEDKEY (numpad Enter, right-Ctrl, etc.)
    bool  isKeyUp     = false;   // if true, emit KEYEVENTF_KEYUP only

    // For KeyCombo — modifiers pressed before vkCode, released after.
    // e.g. Ctrl+C => modifiers={VK_CONTROL}, vkCode='C'
    std::vector<WORD> modifiers;

    // For TypeText — Unicode string injected via SendInput WM_CHAR path.
    std::wstring text;

    // Delay injected AFTER this key action (ms). Allows pacing in replays.
    DWORD postDelayMs = 0;
};

struct Locator {
    // ---- Window identity -------------------------------------------------
    std::wstring windowTitle;
    std::wstring windowClass;
    std::wstring processName;
    DWORD        pid = 0;

    // ---- Element identity -----------------------------------------------
    std::wstring automationId;
    std::wstring name;
    std::wstring className;
    std::wstring controlType;
    std::wstring xPath;

    // ---- Geometry --------------------------------------------------------
    RECT screenRect{};
    RECT windowRelativeRect{};

    // ---- Parent-chain disambiguation ------------------------------------
    std::vector<std::wstring> parentChain;

    // ---- Screenshot paths -----------------------------------------------
    std::wstring clickImagePath;
    std::wstring fullScreenImagePath;
    std::wstring elementImagePath;
    std::wstring windowImagePath;
    std::wstring windowImageAfterPath;

    // ---- Exact click position -------------------------------------------
    POINT clickPointScreen{};
    POINT clickPointWindow{};

    // ---- Click-within-element position ----------------------------------
    POINT  clickOffset{};
    double clickAnchorX = 0.5;
    double clickAnchorY = 0.5;
};

struct Step {
    ActionType type = ActionType::LeftClick;
    Locator    target;

    // ---- Replay coordinates (mouse actions) -----------------------------
    POINT screenPt{};
    POINT windowRelativePt{};
    RECT  windowRect{};

    // ---- Scroll metadata ------------------------------------------------
    int wheelDelta = 0;
    int wheelSteps = 0;

    // ---- Keyboard metadata ----------------------------------------------
    KeyPayload key;

    // ---- Screenshot paths -----------------------------------------------
    std::wstring windowShotPath;
    std::wstring windowShotAfterPath;
    std::wstring elementShotPath;
};

struct ValidationResult {
    bool         ok = false;
    std::wstring message;
    std::wstring strategy;
    double       confidence = 0.0;
};
