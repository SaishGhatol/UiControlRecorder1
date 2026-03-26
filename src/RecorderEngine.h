#pragma once
#include "Model.h"
#include "UiaContext.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>
#include <array>
#include <windows.h>

class RecorderEngine {
public:
    explicit RecorderEngine(UiaContext& uia);
    ~RecorderEngine();

    bool Start();
    void Stop();

    bool IsRecording()       const { return recording_; }
    bool IsProcessingClick() const { return activeClicks_.load() > 0; }
    const std::vector<Step>& Steps() const { return steps_; }

private:
    // ---- hook callbacks --------------------------------------------------
    static RecorderEngine* instance_;
    static HHOOK           mouseHook_;
    static HHOOK           keyboardHook_;
    static LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);

    // ---- hook-thread state -----------------------------------------------
    UiaContext& uia_;
    bool        recording_ = false;
    ULONGLONG   startTick_ = 0;
    POINT       lastHoverPt_{};
    bool        hasHoverPt_ = false;
    ULONGLONG   lastHoverTick_ = 0;

    // ---- keyboard debounce state (hook thread only) ----------------------
    // We coalesce WM_KEYDOWN repeats and merge consecutive character keys
    // into TypeText steps to produce cleaner scripts.
    WORD      lastKeyVk_          = 0;
    ULONGLONG lastKeyTick_        = 0;
    DWORD     lastKeyModState_    = 0; // snapshot of modifier bitmask at last key
    std::wstring pendingText_;         // accumulate typed chars before flushing
    ULONGLONG    pendingTextTick_ = 0; // tick of first char in pending run

    struct ModifierTrack {
        bool isDown = false;
        bool usedInCombo = false;
        WORD scanCode = 0;
        bool extended = false;
    };
    ModifierTrack shiftState_{};
    ModifierTrack ctrlState_{};
    ModifierTrack altState_{};
    ModifierTrack winState_{};
    std::array<bool, 256> comboKeyDown_{};
    std::array<bool, 256> directKeyDown_{};

    // ---- inter-thread event types ----------------------------------------
    struct PendingClick {
        ActionType type = ActionType::LeftClick;
        POINT      clickPt{};
        POINT      hoverPt{};
        bool       hasHoverPt = false;
        HWND       hwndAtClick = nullptr;
        RECT       windowRectAtClick{};
        DWORD      pidAtClick = 0;
        ULONGLONG  clickTick = 0;
        Locator    preClickLocator{};
        bool       hasPreClickLocator = false;
    };

    struct PendingWheel {
        ActionType type = ActionType::ScrollDown;
        POINT      wheelPt{};
        POINT      hoverPt{};
        bool       hasHoverPt = false;
        HWND       hwndAtPoint = nullptr;
        RECT       windowRectAtPoint{};
        DWORD      pidAtPoint = 0;
        ULONGLONG  wheelTick = 0;
        int        wheelDelta = 0;
        Locator    preScrollLocator{};
        bool       hasPreScrollLocator = false;
    };

    // Keyboard events are lightweight — no UIA lookup needed.
    struct PendingKey {
        ActionType   type = ActionType::KeyDown;
        KeyPayload   key{};
        HWND         focusedHwnd = nullptr;
        DWORD        focusedPid  = 0;
        std::wstring windowTitle;
        std::wstring windowClass;
        std::wstring processName;
        ULONGLONG    tick = 0;
    };

    std::thread              workerThread_;
    std::mutex               queueMtx_;
    std::condition_variable  queueCv_;
    std::queue<PendingClick> clickQueue_;
    std::queue<PendingWheel> wheelQueue_;
    std::queue<PendingKey>   keyQueue_;
    std::atomic<bool>        workerRunning_{ false };
    std::atomic<int>         activeClicks_{ 0 };

    std::vector<Step> steps_;
    int               imageCounter_ = 0;
    ULONGLONG         lastCommittedClickTick_ = 0;
    ULONGLONG         lastCommittedWheelTick_ = 0;

    std::wstring      sessionRootDir_;
    std::wstring      sessionWindowDir_;
    std::wstring      sessionElementDir_;

    // ---- hook-thread entry points ----------------------------------------
    void OnMouseMove(POINT pt);
    void OnMouseClick(POINT pt, ActionType type);
    void OnMouseWheel(POINT pt, int delta);
    void OnKeyEvent(WORD vk, WORD scanCode, bool extended, bool isKeyUp, DWORD extraInfo);

    // Helper: flush accumulated text run as a TypeText step
    void FlushPendingText();
    // Helper: get current modifier mask (hook thread)
    DWORD GetModifierMask() const;

    // ---- worker thread ---------------------------------------------------
    void WorkerLoop();
    void ProcessClick(UiaContext& workerUia, const PendingClick& ev);
    void ProcessWheel(UiaContext& workerUia, const PendingWheel& ev);
    void ProcessKey(UiaContext& workerUia, const PendingKey& ev);

    // ---- screenshot helpers ----------------------------------------------
    void SaveImagesForStep(Step& step, POINT actionPoint,
        HWND owningWnd, const RECT& fallbackRect);
    void SaveScrollImagesForStep(Step& step, POINT actionPoint,
        HWND owningWnd, const RECT& fallbackRect);
    void SaveKeyboardImagesForStep(UiaContext& workerUia, Step& step, HWND owningWnd);
    bool TryGetElementRectFromPoint(POINT pt, HWND hwnd, RECT& outRect);
    bool TryGetFocusedElementRect(UiaContext& workerUia, HWND hwnd, RECT& outRect);

    std::wstring BuildStepImageName(const std::wstring& prefix, int idx) const;
    std::wstring GetWindowScreenshotPath(int stepIndex, const wchar_t* suffix = L"") const;
    std::wstring GetElementScreenshotPath(int stepIndex) const;
};
