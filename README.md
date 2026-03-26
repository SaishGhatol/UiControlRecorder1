# UiControlRecorder

A Visual Studio 2022 C++ project for recording and replaying native Windows desktop automation:
**left-clicks, right-clicks, double-clicks, scroll up/down, key presses, key combos, and typed text.**

---

## What it records

| Event | Detail |
|---|---|
| Left / Right / Double click | Window identity, UIA element identity, xPath, screen + window-relative coords, element + window screenshots |
| Scroll Up / Down | Target element, wheel delta, before/after window screenshots |
| Key press | VK code, human-readable name, scan code, extended flag |
| Key combo | Modifier keys + main key (e.g. Ctrl+C, Alt+F4, Win+D) |
| Typed text | Consecutive typeable characters batched into a single TypeText step |

---

## What it does NOT record or replay

- Mouse drag / drop
- Touch / stylus input
- Raw DirectInput / RawInput keyboard (games, some terminals)
- Secure desktop events (UAC prompts, login screen)
- Custom-rendered controls with no UIA exposure and no stable visual region
- IME-composed text with complex dead-key sequences may not round-trip perfectly

---

## Reliability model

### Mouse playback order (per step)
1. UIA action patterns (`InvokePattern`, `TogglePattern`, `SelectionItemPattern`)
2. Recorded UIA xPath tree walk
3. UIA identity search (`AutomationId` / `Name`)
4. Window-relative geometry + UIA identity validation
5. OpenCV template match fallback *(needs `USE_OPENCV_FALLBACK`)*
6. Recorded window-relative click point

### Keyboard playback
- `TypeText` → `SendInput` with `KEYEVENTF_UNICODE` per character (layout-independent)
- `KeyDown` / `KeyUp` → explicit physical key-down and key-up replay for exact order
- `KeyCombo` → modifiers pressed, main key injected, all released atomically
- Target window is brought to foreground before keyboard injection

---

## Script format

Scripts are **UTF-8** files with a `.uir` extension, version `UIR|5`.  
Backward compatible with `UIR|3` and `UIR|4`.

### Mouse step fields (unchanged from v4)
```
type, windowTitle, windowClass, processName, automationId, name, className,
controlType, xPath, pid, screenRect, windowRelativeRect, clickPointScreen,
clickPointWindow, clickOffset, clickAnchorX, clickAnchorY, parentChain,
clickImagePath, elementImagePath, windowImagePath, fullScreenImagePath,
wheelDelta, wheelSteps
```

### Keyboard step fields (new in v5)
```
type           = KeyDown | KeyUp | TypeText | KeyCombo
vkCode         = numeric VK code
vkName         = human-readable name (e.g. "Return", "F5", "A")
scanCode       = hardware scan code (0 = auto on replay)
extended       = 1 if extended key (numpad Enter, right-Ctrl, etc.)
isKeyUp        = 1 for explicit key-up event
modifiers      = comma-separated VK names, e.g. "Control,Shift"
text           = Unicode string (TypeText only)
postDelay      = ms to wait after injection
windowTitle    = focused window at record time
windowClass    = focused window class at record time
processName    = focused process at record time
pid            = focused process ID
```

---

## Screenshot layout

```
screenshots/recording_<timestamp>/
    window/
        window_1.bmp          ← pre-click window
        window_2.bmp
        window_3_before.bmp   ← pre-scroll window
        window_3_after.bmp    ← post-scroll window
    elements/
        element_1.bmp         ← target element region
        element_2.bmp
        element_3.bmp
```

Keyboard steps now also produce screenshots: the active window plus the focused UI element (or the whole window when the focused element has no usable bounds).

---

## Build

Open `UiControlRecorder.sln` in **Visual Studio 2022**, set platform to `x64`, and build.

### Required components
- Windows SDK (any recent 10.0.x)
- C++ Desktop Development workload
- Linked automatically: `uiautomationcore.lib`, `oleaut32.lib`, `ole32.lib`, `Psapi.lib`, `Shcore.lib`

### Optional OpenCV fallback
Add preprocessor macro `USE_OPENCV_FALLBACK` and configure OpenCV include/lib paths.  
Without it the project builds and uses all other strategies.

---

## Run

```bat
REM Record mouse + keyboard
UiControlRecorder.exe record scripts\my_script.uir

REM Replay
UiControlRecorder.exe play scripts\my_script.uir

REM Dry-run (no clicks/keys fired)
UiControlRecorder.exe verify scripts\my_script.uir
```

Press **F8** or **Ctrl+C** to stop recording. F8 itself is NOT recorded.

---

## Output folders

| Path | Contents |
|---|---|
| `scripts/` | `.uir` script files |
| `screenshots/recording_<ts>/` | Per-session BMP screenshots |
| `logs/playback_results.txt` | Pass/fail summary per run |
| `logs/playback_audit.log` | Per-step strategy, confidence, point |

---

## Runtime note

Run this recorder at the **same or higher integrity level** as the target application.  
`SendInput`, low-level hooks, and UIA element access are all affected by Windows UIPI
when integrity levels differ.
