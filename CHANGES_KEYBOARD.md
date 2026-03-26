# Keyboard Recording & Playback — Changes (v2.2)

## New files

### `src/KeyboardUtils.h` / `KeyboardUtils.cpp`
Full VK-name table (100+ keys), serialisable modifiers list, and three injection
helpers: `InjectKey`, `InjectKeyCombo`, `InjectText`.

---

## Modified files

### `src/Model.h`
- Added `ActionType` values: `KeyDown`, `KeyUp`, `TypeText`, `KeyCombo`
- Added `KeyPayload` struct: `vkCode`, `scanCode`, `extended`, `isKeyUp`,
  `modifiers[]`, `text`, `postDelayMs`
- `Step` now carries a `KeyPayload key` field

### `src/RecorderEngine.h` / `.cpp`
**Hook changes**
- Installs a `WH_KEYBOARD_LL` hook alongside the existing mouse hook.
- `KeyboardProc` is **lightweight** — no COM, no UIA, no sleeps. Only enqueues.
- `OnKeyEvent()` runs on the hook thread and does:
  - Ignores key-up events (modifier tracking handled in-band)
  - Auto-repeat suppression (same VK + same modifier state within 50 ms)
  - Typeable-character batching: consecutive characters → accumulate in
    `pendingText_`, flush as a single `TypeText` step on context switch
  - Solo modifier presses (Shift/Ctrl/Alt/Win alone) are silently dropped;
    they are reconstructed as part of `KeyCombo` steps
  - Non-typeable + modifier → `KeyCombo` step
  - Non-typeable without modifier → `KeyDown` step
- `FlushPendingText()` emits the accumulated text run as a step before any
  mouse click, mouse wheel, or `Stop()` call.
- `PendingKey` struct in the worker queue (no UIA lookup needed).
- `ProcessKey()` on the worker thread — builds the `Step` and appends it.

### `src/InputExecutor.h` / `.cpp`
- `ExecuteKeyDown()` — `SendInput` with correct flags
- `ExecuteKeyUp()` — wrapper for key-up only
- `ExecuteTypeText()` — per-character `KEYEVENTF_UNICODE` injection
- `ExecuteKeyCombo()` — modifier sandwich via `InjectKeyCombo()`
- `ExecuteKeyStep()` — dispatcher that calls the right method from a `Step`

### `src/PlaybackEngine.cpp`
- `IsKeyboardAction()` branch before mouse resolution chain
- Optionally focuses recorded window before key injection
- Audit log entries for keyboard steps
- 50 ms inter-step delay for keyboard (vs 300 ms for mouse)

### `src/ScriptSerializer.cpp`
- Script version bumped to `UIR|5`
- Keyboard steps serialised with `vkCode`, `vkName`, `scanCode`, `extended`,
  `isKeyUp`, `modifiers`, `text`, `postDelay`, plus window context fields
- Load is backward-compatible with `UIR|3`, `UIR|4`, `UIR|5`
- `vkName` round-trips through `NameToVk()` so scripts are portable across
  machines with different keyboard layouts

### `src/main.cpp`
- Updated usage / help text
- `verify` mode auto-passes keyboard steps (nothing to spatially resolve)

### `UiControlRecorder.vcxproj`
- Added `src\KeyboardUtils.cpp` to the `<ClCompile>` item group
- Added `src\KeyboardUtils.h` to the `<ClInclude>` item group

---

## Known limitations

1. **UIPI elevation boundary** — Run recorder and target at the same integrity
   level. `SendInput` and low-level hooks are silently blocked across levels.
2. **IME / dead-key composition** — Characters typed through an IME (CJK, etc.)
   may not capture correctly; replay via `KEYEVENTF_UNICODE` will still inject
   the correct codepoints if the composed character reaches the hook.
3. **DirectInput / RawInput apps** (games) — bypass `SendInput`; not replayable.
4. **Secure desktop** (UAC, login) — low-level hooks are not delivered there.
5. **Inter-character delay** — defaults to 0 ms (max speed). For slow legacy
   text fields, set `postDelayMs` in the step or edit `InjectText()` call site.


## Replay accuracy hardening patch
- strengthened UIA identity validation using AutomationId + Name + ClassName + ControlType
- added wider descendant search fallback for ambiguous elements
- improved OpenCV fallback with grayscale matching, more scales, and retry capture
- hardened mouse injection with repeated SendInput attempts and safer message fallback
- increased playback retry attempts and UI stabilization delays
