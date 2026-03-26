#include "RecorderEngine.h"
#include "UiaUtils.h"
#include "WinHelpers.h"
#include "KeyboardUtils.h"

#include <windows.h>
#include <cmath>
#include <algorithm>
#include <objbase.h>
#include <sstream>

namespace {

    double Clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

    RECT GetVirtualScreenRect() {
        RECT rc{};
        rc.left   = GetSystemMetrics(SM_XVIRTUALSCREEN);
        rc.top    = GetSystemMetrics(SM_YVIRTUALSCREEN);
        rc.right  = rc.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        rc.bottom = rc.top  + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        return rc;
    }

    RECT ClampRect(const RECT& rc, const RECT& bounds) {
        RECT o = rc;
        o.left   = max(bounds.left,  o.left);
        o.top    = max(bounds.top,   o.top);
        o.right  = min(bounds.right, o.right);
        o.bottom = min(bounds.bottom,o.bottom);
        return o;
    }

    RECT RawClickRect(POINT pt, int half) {
        RECT rc{ pt.x-half, pt.y-half, pt.x+half, pt.y+half };
        return ClampRect(rc, GetVirtualScreenRect());
    }

    RECT ExpandRect(const RECT& rc, int pad) {
        RECT e = NormalizeRect(rc);
        e.left -= pad; e.top -= pad; e.right += pad; e.bottom += pad;
        return ClampRect(e, GetVirtualScreenRect());
    }

    bool HasArea(const RECT& rc) { return (rc.right > rc.left) && (rc.bottom > rc.top); }

    void MergeLocatorPreferFilled(const Locator& src, Locator& dst) {
        if (dst.windowTitle.empty()) dst.windowTitle = src.windowTitle;
        if (dst.windowClass.empty()) dst.windowClass = src.windowClass;
        if (dst.processName.empty()) dst.processName = src.processName;
        if (dst.pid == 0) dst.pid = src.pid;
        if (dst.automationId.empty()) dst.automationId = src.automationId;
        if (dst.name.empty()) dst.name = src.name;
        if (dst.className.empty()) dst.className = src.className;
        if (dst.controlType.empty()) dst.controlType = src.controlType;
        if (dst.xPath.empty()) dst.xPath = src.xPath;
        if (!HasArea(dst.screenRect) && HasArea(src.screenRect)) dst.screenRect = src.screenRect;
        if (!HasArea(dst.windowRelativeRect) && HasArea(src.windowRelativeRect)) dst.windowRelativeRect = src.windowRelativeRect;
        if (dst.parentChain.empty() && !src.parentChain.empty()) dst.parentChain = src.parentChain;
        if (dst.clickImagePath.empty()) dst.clickImagePath = src.clickImagePath;
        if (dst.fullScreenImagePath.empty()) dst.fullScreenImagePath = src.fullScreenImagePath;
        if (dst.elementImagePath.empty()) dst.elementImagePath = src.elementImagePath;
        if (dst.windowImagePath.empty()) dst.windowImagePath = src.windowImagePath;
        if (dst.windowImageAfterPath.empty()) dst.windowImageAfterPath = src.windowImageAfterPath;
    }

    // Returns the current modifier bitmask (VK states).
    DWORD SnapshotModifiers() {
        DWORD m = 0;
        if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) m |= 0x01;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 0x02;
        if (GetAsyncKeyState(VK_MENU)    & 0x8000) m |= 0x04;
        if (GetAsyncKeyState(VK_LWIN)    & 0x8000) m |= 0x08;
        if (GetAsyncKeyState(VK_RWIN)    & 0x8000) m |= 0x08;
        return m;
    }

    // True if this VK produces a visible Unicode character when typed normally
    // (and therefore should be batched into a TypeText step).
    bool IsTypeable(WORD vk, DWORD modMask) {
        // Discard if any non-Shift modifier is held
        const DWORD nonShift = modMask & ~0x01u;
        if (nonShift) return false;
        if (vk >= 0x20 && vk <= 0x5A) return true; // space, 0-9, A-Z
        if (vk >= VK_OEM_1 && vk <= VK_OEM_8) return true;
        if (vk == VK_OEM_PLUS || vk == VK_OEM_COMMA ||
            vk == VK_OEM_MINUS|| vk == VK_OEM_PERIOD) return true;
        // Numpad digits/operators (without NumLock guard — let OS decide)
        if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) return true;
        return false;
    }

} // namespace

// ---------------------------------------------------------------------------
RecorderEngine* RecorderEngine::instance_  = nullptr;
HHOOK           RecorderEngine::mouseHook_ = nullptr;
HHOOK           RecorderEngine::keyboardHook_ = nullptr;

RecorderEngine::RecorderEngine(UiaContext& uia) : uia_(uia) {}
RecorderEngine::~RecorderEngine() { Stop(); }

bool RecorderEngine::Start() {
    if (recording_) return true;

    steps_.clear();
    imageCounter_             = 0;
    startTick_                = GetTickCount64();
    lastCommittedClickTick_   = 0;
    lastCommittedWheelTick_   = 0;
    lastKeyVk_                = 0;
    lastKeyTick_              = 0;
    lastKeyModState_          = 0;
    pendingText_.clear();
    pendingTextTick_          = 0;
    shiftState_ = {};
    ctrlState_  = {};
    altState_   = {};
    winState_   = {};
    comboKeyDown_.fill(false);
    directKeyDown_.fill(false);

    const auto screenshotsDir = JoinPath(GetExeDirectory(), L"screenshots");
    const auto sessionName    = MakeSafePathComponent(L"recording_" + GetTimestampString());
    sessionRootDir_    = JoinPath(screenshotsDir, sessionName);
    sessionWindowDir_  = JoinPath(sessionRootDir_, L"window");
    sessionElementDir_ = JoinPath(sessionRootDir_, L"elements");

    CreateDirectoryRecursive(sessionWindowDir_);
    CreateDirectoryRecursive(sessionElementDir_);

    hasHoverPt_   = false;
    lastHoverTick_= 0;

    {
        std::lock_guard<std::mutex> lk(queueMtx_);
        while (!clickQueue_.empty())    clickQueue_.pop();
        while (!wheelQueue_.empty())    wheelQueue_.pop();
        while (!keyQueue_.empty())      keyQueue_.pop();
    }

    workerRunning_.store(true);
    activeClicks_.store(0);

    workerThread_ = std::thread([this] { WorkerLoop(); });

    instance_     = this;
    mouseHook_    = SetWindowsHookExW(WH_MOUSE_LL,    MouseProc,    nullptr, 0);
    keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, nullptr, 0);

    recording_ = (mouseHook_ != nullptr); // keyboard hook is optional

    if (!recording_) {
        workerRunning_.store(false);
        queueCv_.notify_all();
        if (workerThread_.joinable()) workerThread_.join();
    }
    return recording_;
}

void RecorderEngine::Stop() {
    if (!recording_) return;

    // Flush any pending text before stopping
    FlushPendingText();

    if (mouseHook_)    { UnhookWindowsHookEx(mouseHook_);    mouseHook_    = nullptr; }
    if (keyboardHook_) { UnhookWindowsHookEx(keyboardHook_); keyboardHook_ = nullptr; }

    instance_  = nullptr;
    recording_ = false;

    workerRunning_.store(false);
    queueCv_.notify_all();
    if (workerThread_.joinable()) workerThread_.join();
}

// ---------------------------------------------------------------------------
// Hook: Mouse
// ---------------------------------------------------------------------------
void RecorderEngine::OnMouseMove(POINT pt) {
    const ULONGLONG now = GetTickCount64();
    if (hasHoverPt_ &&
        std::abs(pt.x - lastHoverPt_.x) < 4 &&
        std::abs(pt.y - lastHoverPt_.y) < 4 &&
        (now - lastHoverTick_) < 60)
        return;
    lastHoverPt_  = pt;
    hasHoverPt_   = true;
    lastHoverTick_= now;
}

void RecorderEngine::OnMouseClick(POINT pt, ActionType type) {
    if (GetTickCount64() - startTick_ < 200) return;

    // A mouse click terminates any pending text run
    FlushPendingText();

    PendingClick ev{};
    ev.type      = type;
    ev.clickPt   = pt;
    const ULONGLONG now = GetTickCount64();
    if (hasHoverPt_ && (now - lastHoverTick_ <= 1500)) {
        ev.hoverPt    = lastHoverPt_;
        ev.hasHoverPt = true;
    } else {
        ev.hoverPt    = pt;
        ev.hasHoverPt = false;
    }
    HWND h = WindowFromPoint(pt);
    if (h) h = GetAncestor(h, GA_ROOT);
    ev.hwndAtClick = h;
    if (h) { GetWindowRect(h, &ev.windowRectAtClick); GetWindowThreadProcessId(h, &ev.pidAtClick); }
    ev.clickTick = now;
    ev.hasPreClickLocator = BuildHoverLocatorFromPoint(uia_, pt, ev.preClickLocator);

    activeClicks_.fetch_add(1);
    { std::lock_guard<std::mutex> lk(queueMtx_); clickQueue_.push(ev); }
    queueCv_.notify_one();
}

void RecorderEngine::OnMouseWheel(POINT pt, int delta) {
    if (GetTickCount64() - startTick_ < 200) return;
    if (delta == 0) return;

    FlushPendingText();

    PendingWheel ev{};
    ev.type       = (delta > 0) ? ActionType::ScrollUp : ActionType::ScrollDown;
    ev.wheelPt    = pt;
    ev.wheelDelta = delta;
    const ULONGLONG now = GetTickCount64();
    if (hasHoverPt_ && (now - lastHoverTick_ <= 1500)) {
        ev.hoverPt    = lastHoverPt_;
        ev.hasHoverPt = true;
    } else {
        ev.hoverPt    = pt;
        ev.hasHoverPt = false;
    }
    HWND h = WindowFromPoint(pt);
    if (h) h = GetAncestor(h, GA_ROOT);
    ev.hwndAtPoint = h;
    if (h) { GetWindowRect(h, &ev.windowRectAtPoint); GetWindowThreadProcessId(h, &ev.pidAtPoint); }
    ev.wheelTick = now;
    ev.hasPreScrollLocator = BuildHoverLocatorFromPoint(uia_, pt, ev.preScrollLocator);

    activeClicks_.fetch_add(1);
    { std::lock_guard<std::mutex> lk(queueMtx_); wheelQueue_.push(ev); }
    queueCv_.notify_one();
}

// ---------------------------------------------------------------------------
// Hook: Keyboard
// ---------------------------------------------------------------------------
DWORD RecorderEngine::GetModifierMask() const { return SnapshotModifiers(); }

void RecorderEngine::FlushPendingText() {
    // Keyboard capture is now key-accurate. We no longer batch printable
    // characters into TypeText steps because that loses the exact key sequence
    // the user pressed.
    pendingText_.clear();
    pendingTextTick_ = 0;
}

void RecorderEngine::OnKeyEvent(WORD vk, WORD scanCode, bool extended, bool isKeyUp, DWORD /*extraInfo*/) {
    if (GetTickCount64() - startTick_ < 200) return;
    if (vk == VK_F8) return;

    const ULONGLONG now = GetTickCount64();
    auto modifierState = [&](WORD key) -> ModifierTrack* {
        switch (NormalizeModifierVk(key)) {
        case VK_SHIFT:   return &shiftState_;
        case VK_CONTROL: return &ctrlState_;
        case VK_MENU:    return &altState_;
        case VK_LWIN:
        case VK_RWIN:    return &winState_;
        default:         return nullptr;
        }
    };

    auto captureFocus = [&](PendingKey& ev) {
        HWND fg = GetForegroundWindow();
        if (fg) fg = GetAncestor(fg, GA_ROOT);
        ev.focusedHwnd = fg;
        if (fg) {
            GetWindowThreadProcessId(fg, &ev.focusedPid);
            ev.windowTitle = GetWindowTextString(fg);
            ev.windowClass = GetClassNameString(fg);
            ev.processName = GetProcessName(fg);
        }
    };

    auto queueKey = [&](PendingKey& ev) {
        activeClicks_.fetch_add(1);
        { std::lock_guard<std::mutex> lk(queueMtx_); keyQueue_.push(ev); }
        queueCv_.notify_one();
    };

    const WORD normVk = IsModifierVk(vk) ? NormalizeModifierVk(vk) : vk;
    if (normVk < comboKeyDown_.size()) {
        if (!isKeyUp && comboKeyDown_[normVk] && (now - lastKeyTick_) < 20) return;
    }

    if (IsModifierVk(vk)) {
        ModifierTrack* st = modifierState(vk);
        if (!st) return;

        if (!isKeyUp) {
            st->isDown = true;
            st->scanCode = scanCode;
            st->extended = extended;
            lastKeyVk_ = normVk;
            lastKeyTick_ = now;
            lastKeyModState_ = SnapshotModifiers();
            return;
        }

        if (!st->isDown) return;
        if (st->usedInCombo) {
            st->isDown = false;
            st->usedInCombo = false;
            st->scanCode = 0;
            st->extended = false;
            return;
        }

        PendingKey downEv{};
        downEv.type = ActionType::KeyDown;
        downEv.tick = now;
        downEv.key.vkCode = normVk;
        downEv.key.scanCode = st->scanCode;
        downEv.key.extended = st->extended;
        downEv.key.isKeyUp = false;
        captureFocus(downEv);
        queueKey(downEv);

        PendingKey upEv = downEv;
        upEv.type = ActionType::KeyUp;
        upEv.key.isKeyUp = true;
        queueKey(upEv);

        st->isDown = false;
        st->usedInCombo = false;
        st->scanCode = 0;
        st->extended = false;
        return;
    }

    if (!isKeyUp) {
        lastKeyVk_ = vk;
        lastKeyTick_ = now;
        lastKeyModState_ = SnapshotModifiers();

        PendingKey ev{};
        ev.tick = now;
        ev.key.vkCode = vk;
        ev.key.scanCode = scanCode;
        ev.key.extended = extended;
        ev.key.isKeyUp = false;

        if (shiftState_.isDown)   ev.key.modifiers.push_back(VK_SHIFT);
        if (ctrlState_.isDown)    ev.key.modifiers.push_back(VK_CONTROL);
        if (altState_.isDown)     ev.key.modifiers.push_back(VK_MENU);
        if (winState_.isDown)     ev.key.modifiers.push_back(VK_LWIN);

        if (!ev.key.modifiers.empty()) {
            ev.type = ActionType::KeyCombo;
            if (shiftState_.isDown) shiftState_.usedInCombo = true;
            if (ctrlState_.isDown)  ctrlState_.usedInCombo = true;
            if (altState_.isDown)   altState_.usedInCombo = true;
            if (winState_.isDown)   winState_.usedInCombo = true;
            if (vk < comboKeyDown_.size()) comboKeyDown_[vk] = true;
        } else {
            ev.type = ActionType::KeyDown;
            if (vk < directKeyDown_.size()) directKeyDown_[vk] = true;
        }

        captureFocus(ev);
        queueKey(ev);
        return;
    }

    if (vk < comboKeyDown_.size() && comboKeyDown_[vk]) {
        comboKeyDown_[vk] = false;
        return;
    }
    if (!(vk < directKeyDown_.size() && directKeyDown_[vk])) return;
    directKeyDown_[vk] = false;

    PendingKey ev{};
    ev.type = ActionType::KeyUp;
    ev.tick = now;
    ev.key.vkCode = vk;
    ev.key.scanCode = scanCode;
    ev.key.extended = extended;
    ev.key.isKeyUp = true;
    captureFocus(ev);
    queueKey(ev);
}

// ---------------------------------------------------------------------------
// Worker thread
// ---------------------------------------------------------------------------
void RecorderEngine::WorkerLoop() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    UiaContext workerUia;
    workerUia.Init();

    while (true) {
        PendingClick clickEv{};
        PendingWheel wheelEv{};
        PendingKey   keyEv{};
        bool hasClick = false, hasWheel = false, hasKey = false;

        {
            std::unique_lock<std::mutex> lk(queueMtx_);
            queueCv_.wait(lk, [this] {
                return !clickQueue_.empty() || !wheelQueue_.empty() ||
                       !keyQueue_.empty()   || !workerRunning_.load();
            });

            if (!clickQueue_.empty()) {
                clickEv = clickQueue_.front(); clickQueue_.pop(); hasClick = true;
            } else if (!wheelQueue_.empty()) {
                wheelEv = wheelQueue_.front(); wheelQueue_.pop(); hasWheel = true;
            } else if (!keyQueue_.empty()) {
                keyEv = keyQueue_.front(); keyQueue_.pop(); hasKey = true;
            } else if (!workerRunning_.load()) {
                break;
            }
        }

        if (hasClick) { ProcessClick(workerUia, clickEv); activeClicks_.fetch_sub(1); }
        else if (hasWheel) { ProcessWheel(workerUia, wheelEv); activeClicks_.fetch_sub(1); }
        else if (hasKey)   { ProcessKey(workerUia, keyEv);     activeClicks_.fetch_sub(1); }
    }

    if (SUCCEEDED(hr)) CoUninitialize();
}

// ---------------------------------------------------------------------------
// ProcessClick
// ---------------------------------------------------------------------------
void RecorderEngine::ProcessClick(UiaContext& workerUia, const PendingClick& ev) {
    const POINT clickPt   = ev.clickPt;
    const HWND  owningWnd = ev.hwndAtClick;

    Step s{};
    s.type             = ev.type;
    s.screenPt         = clickPt;
    s.windowRect       = ev.windowRectAtClick;

    if (HasArea(ev.windowRectAtClick)) {
        s.windowRelativePt.x = clickPt.x - ev.windowRectAtClick.left;
        s.windowRelativePt.y = clickPt.y - ev.windowRectAtClick.top;
    }

    if (ev.hasPreClickLocator) s.target = ev.preClickLocator;

    Locator resolved{};
    bool gotUia = BuildLocatorFromPoint(workerUia, clickPt, resolved);
    if (!gotUia && ev.hasHoverPt && (ev.hoverPt.x != clickPt.x || ev.hoverPt.y != clickPt.y))
        gotUia = BuildLocatorFromPoint(workerUia, ev.hoverPt, resolved);

    if (gotUia) {
        Locator merged = resolved;
        if (ev.hasPreClickLocator) {
            MergeLocatorPreferFilled(ev.preClickLocator, merged);
            if (HasArea(ev.preClickLocator.screenRect)) {
                merged.screenRect         = ev.preClickLocator.screenRect;
                merged.windowRelativeRect = ev.preClickLocator.windowRelativeRect;
            }
        }
        s.target = merged;
    } else {
        RECT raw = RawClickRect(clickPt, 20);
        s.target.screenRect = raw;
        if (owningWnd) {
            s.target.windowTitle = GetWindowTextString(owningWnd);
            s.target.windowClass = GetClassNameString(owningWnd);
            s.target.processName = GetProcessName(owningWnd);
            s.target.pid         = ev.pidAtClick;
            s.target.windowRelativeRect = ToWindowRelativeRect(owningWnd, raw);
        }
        if (ev.hasPreClickLocator) {
            MergeLocatorPreferFilled(ev.preClickLocator, s.target);
            if (HasArea(ev.preClickLocator.screenRect)) {
                s.target.screenRect         = ev.preClickLocator.screenRect;
                s.target.windowRelativeRect = ev.preClickLocator.windowRelativeRect;
            }
        }
    }

    s.target.clickPointScreen = clickPt;
    s.target.pid = (s.target.pid == 0) ? ev.pidAtClick : s.target.pid;
    if (owningWnd && HasArea(ev.windowRectAtClick)) {
        s.target.clickPointWindow.x = clickPt.x - ev.windowRectAtClick.left;
        s.target.clickPointWindow.y = clickPt.y - ev.windowRectAtClick.top;
    }

    RECT rc = NormalizeRect(s.target.screenRect);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        s.target.clickOffset.x = clickPt.x - rc.left;
        s.target.clickOffset.y = clickPt.y - rc.top;
        s.target.clickAnchorX  = Clamp01(static_cast<double>(s.target.clickOffset.x) / w);
        s.target.clickAnchorY  = Clamp01(static_cast<double>(s.target.clickOffset.y) / h);
    } else {
        s.target.clickOffset  = POINT{0,0};
        s.target.clickAnchorX = 0.5;
        s.target.clickAnchorY = 0.5;
    }

    RECT fallbackRect = RawClickRect(ev.hasHoverPt ? ev.hoverPt : clickPt, 40);
    SaveImagesForStep(s, clickPt, owningWnd, fallbackRect);

    const int dblTime = static_cast<int>(GetDoubleClickTime());
    const int dblCx   = GetSystemMetrics(SM_CXDOUBLECLK);
    const int dblCy   = GetSystemMetrics(SM_CYDOUBLECLK);

    if (s.type == ActionType::LeftClick && !steps_.empty()) {
        Step& prev = steps_.back();
        const bool recentEnough =
            prev.type == ActionType::LeftClick &&
            lastCommittedClickTick_ > 0 &&
            ev.clickTick >= lastCommittedClickTick_ &&
            (ev.clickTick - lastCommittedClickTick_) <= static_cast<ULONGLONG>(dblTime);
        const bool sameWindow =
            prev.target.windowTitle == s.target.windowTitle &&
            prev.target.windowClass == s.target.windowClass;
        const bool closeEnough =
            std::abs(prev.target.clickPointScreen.x - s.target.clickPointScreen.x) <= dblCx &&
            std::abs(prev.target.clickPointScreen.y - s.target.clickPointScreen.y) <= dblCy;
        if (recentEnough && sameWindow && closeEnough) {
            s.type = ActionType::DoubleClick;
            steps_.back() = s;
            lastCommittedClickTick_ = ev.clickTick;
            return;
        }
    }

    steps_.push_back(s);
    lastCommittedClickTick_ = ev.clickTick;
}

// ---------------------------------------------------------------------------
// ProcessWheel
// ---------------------------------------------------------------------------
void RecorderEngine::ProcessWheel(UiaContext& workerUia, const PendingWheel& ev) {
    const POINT wheelPt   = ev.wheelPt;
    const HWND  owningWnd = ev.hwndAtPoint;

    Step s{};
    s.type       = ev.type;
    s.screenPt   = wheelPt;
    s.windowRect = ev.windowRectAtPoint;
    s.wheelDelta = ev.wheelDelta;
    s.wheelSteps = max(1, std::abs(ev.wheelDelta) / WHEEL_DELTA);

    if (HasArea(ev.windowRectAtPoint)) {
        s.windowRelativePt.x = wheelPt.x - ev.windowRectAtPoint.left;
        s.windowRelativePt.y = wheelPt.y - ev.windowRectAtPoint.top;
    }

    if (ev.hasPreScrollLocator) s.target = ev.preScrollLocator;

    Locator resolved{};
    bool gotUia = BuildLocatorFromPoint(workerUia, wheelPt, resolved);
    if (!gotUia && ev.hasHoverPt && (ev.hoverPt.x != wheelPt.x || ev.hoverPt.y != wheelPt.y))
        gotUia = BuildLocatorFromPoint(workerUia, ev.hoverPt, resolved);

    if (gotUia) {
        Locator merged = resolved;
        if (ev.hasPreScrollLocator) {
            MergeLocatorPreferFilled(ev.preScrollLocator, merged);
            if (HasArea(ev.preScrollLocator.screenRect)) {
                merged.screenRect         = ev.preScrollLocator.screenRect;
                merged.windowRelativeRect = ev.preScrollLocator.windowRelativeRect;
            }
        }
        s.target = merged;
    } else {
        RECT raw = RawClickRect(wheelPt, 40);
        s.target.screenRect = raw;
        if (owningWnd) {
            s.target.windowTitle = GetWindowTextString(owningWnd);
            s.target.windowClass = GetClassNameString(owningWnd);
            s.target.processName = GetProcessName(owningWnd);
            s.target.pid         = ev.pidAtPoint;
            s.target.windowRelativeRect = ToWindowRelativeRect(owningWnd, raw);
        }
        if (ev.hasPreScrollLocator) {
            MergeLocatorPreferFilled(ev.preScrollLocator, s.target);
            if (HasArea(ev.preScrollLocator.screenRect)) {
                s.target.screenRect         = ev.preScrollLocator.screenRect;
                s.target.windowRelativeRect = ev.preScrollLocator.windowRelativeRect;
            }
        }
    }

    s.target.clickPointScreen = wheelPt;
    s.target.pid = (s.target.pid == 0) ? ev.pidAtPoint : s.target.pid;
    if (owningWnd && HasArea(ev.windowRectAtPoint)) {
        s.target.clickPointWindow.x = wheelPt.x - ev.windowRectAtPoint.left;
        s.target.clickPointWindow.y = wheelPt.y - ev.windowRectAtPoint.top;
    }

    RECT rc = NormalizeRect(s.target.screenRect);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        s.target.clickOffset.x = wheelPt.x - rc.left;
        s.target.clickOffset.y = wheelPt.y - rc.top;
        s.target.clickAnchorX  = Clamp01(static_cast<double>(s.target.clickOffset.x) / w);
        s.target.clickAnchorY  = Clamp01(static_cast<double>(s.target.clickOffset.y) / h);
    } else {
        s.target.clickOffset  = POINT{0,0};
        s.target.clickAnchorX = 0.5;
        s.target.clickAnchorY = 0.5;
    }

    RECT fallbackRect = RawClickRect(ev.hasHoverPt ? ev.hoverPt : wheelPt, 60);
    SaveScrollImagesForStep(s, wheelPt, owningWnd, fallbackRect);

    steps_.push_back(s);
    lastCommittedWheelTick_ = ev.wheelTick;
}

// ---------------------------------------------------------------------------
// ProcessKey — runs on the worker thread
// ---------------------------------------------------------------------------
void RecorderEngine::ProcessKey(UiaContext& workerUia, const PendingKey& ev) {
    Step s{};
    s.type = ev.type;
    s.key  = ev.key;

    s.target.windowTitle = ev.windowTitle;
    s.target.windowClass = ev.windowClass;
    s.target.processName = ev.processName;
    s.target.pid         = ev.focusedPid;

    SaveKeyboardImagesForStep(workerUia, s, ev.focusedHwnd);
    steps_.push_back(s);
}

// ---------------------------------------------------------------------------
// Screenshot helpers (unchanged from original)
// ---------------------------------------------------------------------------
void RecorderEngine::SaveImagesForStep(Step& step, POINT clickPoint,
    HWND owningWnd, const RECT& fallbackRect) {

    const int idx = ++imageCounter_;
    CreateDirectoryRecursive(sessionWindowDir_);
    CreateDirectoryRecursive(sessionElementDir_);

    const auto windowPath  = GetWindowScreenshotPath(idx);
    const auto elementPath = GetElementScreenshotPath(idx);

    RECT windowRect{};
    if (owningWnd) GetWindowRect(owningWnd, &windowRect);
    if (!HasArea(windowRect)) windowRect = GetVirtualScreenRect();

    if (SaveRectAsBmp(windowPath, windowRect, owningWnd)) {
        step.target.windowImagePath    = windowPath;
        step.target.fullScreenImagePath= windowPath;
        step.windowShotPath            = windowPath;
    }

    RECT targetRect = step.target.screenRect;
    if (!HasArea(targetRect)) targetRect = fallbackRect;
    if (owningWnd) {
        RECT wr{}; if (GetWindowRect(owningWnd, &wr) && HasArea(wr)) targetRect = ClampRect(targetRect, wr);
    }
    targetRect = HasArea(targetRect) ? ExpandRect(targetRect, 4) : ExpandRect(fallbackRect, 2);

    if (SaveRectAsBmp(elementPath, targetRect, owningWnd)) {
        step.target.elementImagePath = elementPath;
        step.target.clickImagePath   = elementPath;
        step.elementShotPath         = elementPath;
    }
}

void RecorderEngine::SaveScrollImagesForStep(Step& step, POINT actionPoint,
    HWND owningWnd, const RECT& fallbackRect) {

    const int idx = ++imageCounter_;
    CreateDirectoryRecursive(sessionWindowDir_);
    CreateDirectoryRecursive(sessionElementDir_);

    const auto windowBeforePath = GetWindowScreenshotPath(idx, L"_before");
    const auto windowAfterPath  = GetWindowScreenshotPath(idx, L"_after");
    const auto elementPath      = GetElementScreenshotPath(idx);

    RECT windowRect{};
    if (owningWnd) GetWindowRect(owningWnd, &windowRect);
    if (!HasArea(windowRect)) windowRect = GetVirtualScreenRect();

    if (SaveRectAsBmp(windowBeforePath, windowRect, owningWnd)) {
        step.target.windowImagePath    = windowBeforePath;
        step.target.fullScreenImagePath= windowBeforePath;
        step.windowShotPath            = windowBeforePath;
    }

    RECT targetRect{};
    if (!TryGetElementRectFromPoint(actionPoint, owningWnd, targetRect)) targetRect = fallbackRect;
    if (owningWnd) {
        RECT wr{}; if (GetWindowRect(owningWnd, &wr) && HasArea(wr)) targetRect = ClampRect(targetRect, wr);
    }
    targetRect = HasArea(targetRect) ? ExpandRect(targetRect, 6) : ExpandRect(fallbackRect, 8);

    if (SaveRectAsBmp(elementPath, targetRect, owningWnd)) {
        step.target.elementImagePath = elementPath;
        step.target.clickImagePath   = elementPath;
        step.elementShotPath         = elementPath;
    }

    SleepMs(120);
    RECT afterRect{};
    if (owningWnd) GetWindowRect(owningWnd, &afterRect);
    if (!HasArea(afterRect)) afterRect = windowRect;
    if (SaveRectAsBmp(windowAfterPath, afterRect, owningWnd)) {
        step.target.windowImageAfterPath = windowAfterPath;
        step.windowShotAfterPath         = windowAfterPath;
    }
}

void RecorderEngine::SaveKeyboardImagesForStep(UiaContext& workerUia, Step& step, HWND owningWnd) {
    const int idx = ++imageCounter_;
    CreateDirectoryRecursive(sessionWindowDir_);
    CreateDirectoryRecursive(sessionElementDir_);

    const auto windowPath  = GetWindowScreenshotPath(idx);
    const auto elementPath = GetElementScreenshotPath(idx);

    RECT windowRect{};
    if (owningWnd) GetWindowRect(owningWnd, &windowRect);
    if (!HasArea(windowRect)) windowRect = GetVirtualScreenRect();

    if (SaveRectAsBmp(windowPath, windowRect, owningWnd)) {
        step.target.windowImagePath = windowPath;
        step.target.fullScreenImagePath = windowPath;
        step.windowShotPath = windowPath;
    }

    RECT targetRect{};
    if (!TryGetFocusedElementRect(workerUia, owningWnd, targetRect)) {
        targetRect = windowRect;
    }
    if (owningWnd) {
        RECT wr{};
        if (GetWindowRect(owningWnd, &wr) && HasArea(wr)) targetRect = ClampRect(targetRect, wr);
    }
    targetRect = HasArea(targetRect) ? ExpandRect(targetRect, 6) : windowRect;
    step.target.screenRect = targetRect;
    if (owningWnd) step.target.windowRelativeRect = ToWindowRelativeRect(owningWnd, targetRect);

    if (SaveRectAsBmp(elementPath, targetRect, owningWnd)) {
        step.target.elementImagePath = elementPath;
        step.target.clickImagePath   = elementPath;
        step.elementShotPath         = elementPath;
    }
}

bool RecorderEngine::TryGetFocusedElementRect(UiaContext& workerUia, HWND hwnd, RECT& outRect) {
    if (!workerUia.Get()) return false;

    Microsoft::WRL::ComPtr<IUIAutomationElement> focused;
    if (FAILED(workerUia.Get()->GetFocusedElement(focused.GetAddressOf())) || !focused) return false;

    RECT rc{};
    if (FAILED(focused->get_CurrentBoundingRectangle(&rc))) return false;
    rc = NormalizeRect(rc);
    if (!HasArea(rc)) return false;

    if (hwnd) {
        RECT wr{};
        if (GetWindowRect(hwnd, &wr) && HasArea(wr)) {
            rc = ClampRect(rc, wr);
            if (!HasArea(rc)) return false;
        }
    }
    outRect = rc;
    return true;
}

bool RecorderEngine::TryGetElementRectFromPoint(POINT pt, HWND hwnd, RECT& outRect) {
    Locator loc{};
    if (BuildHoverLocatorFromPoint(uia_, pt, loc) && HasArea(loc.screenRect)) {
        outRect = NormalizeRect(loc.screenRect);
        return true;
    }
    RECT wr{};
    if (!hwnd || !GetWindowRect(hwnd, &wr) || !HasArea(wr)) wr = GetVirtualScreenRect();
    RECT r{ pt.x-80, pt.y-80, pt.x+80, pt.y+80 };
    outRect = ClampRect(r, wr);
    return HasArea(outRect);
}

std::wstring RecorderEngine::BuildStepImageName(const std::wstring& prefix, int idx) const {
    return prefix + L"_" + std::to_wstring(idx) + L".bmp";
}
std::wstring RecorderEngine::GetWindowScreenshotPath(int stepIndex, const wchar_t* suffix) const {
    std::wstring name = L"window_" + std::to_wstring(stepIndex);
    if (suffix && *suffix) name += suffix;
    name += L".bmp";
    return JoinPath(sessionWindowDir_, name);
}
std::wstring RecorderEngine::GetElementScreenshotPath(int stepIndex) const {
    return JoinPath(sessionElementDir_, L"element_" + std::to_wstring(stepIndex) + L".bmp");
}

// ---------------------------------------------------------------------------
// Hook callbacks (static)
// ---------------------------------------------------------------------------
LRESULT CALLBACK RecorderEngine::MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && instance_) {
        auto* m = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        if      (wParam == WM_MOUSEMOVE)   instance_->OnMouseMove(m->pt);
        else if (wParam == WM_LBUTTONDOWN) instance_->OnMouseClick(m->pt, ActionType::LeftClick);
        else if (wParam == WM_RBUTTONDOWN) instance_->OnMouseClick(m->pt, ActionType::RightClick);
        else if (wParam == WM_LBUTTONDBLCLK) instance_->OnMouseClick(m->pt, ActionType::DoubleClick);
        else if (wParam == WM_MOUSEWHEEL) {
            const int delta = GET_WHEEL_DELTA_WPARAM(m->mouseData);
            instance_->OnMouseWheel(m->pt, delta);
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK RecorderEngine::KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && instance_) {
        auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        // WM_KEYDOWN / WM_SYSKEYDOWN = key pressed
        // WM_KEYUP   / WM_SYSKEYUP   = key released
        const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        const bool extended = (k->flags & LLKHF_EXTENDED) != 0;
        instance_->OnKeyEvent(
            static_cast<WORD>(k->vkCode),
            static_cast<WORD>(k->scanCode),
            extended,
            isUp,
            k->dwExtraInfo
        );
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
