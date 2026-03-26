#pragma once
// KeyboardUtils.h
// Helpers for translating VK codes to/from names, and for injecting keyboard
// input via SendInput. Shared between RecorderEngine and InputExecutor.

#include <windows.h>
#include <string>
#include <vector>

// ---- VK name <-> code mapping ------------------------------------------

// Returns a short, serialisable name for a VK code, e.g. VK_RETURN => "Return".
// Returns empty string for unknown codes (caller should use numeric fallback).
std::wstring VkToName(WORD vk);

// Parses a VK name back to code. Returns 0 if unrecognised.
// Also accepts decimal strings like "0x41".
WORD NameToVk(const std::wstring& name);

// Serialize/deserialize a comma-separated list of VK names for the modifiers vector.
std::wstring ModifiersToString(const std::vector<WORD>& mods);
std::vector<WORD> StringToModifiers(const std::wstring& s);

// Returns true if vk is a modifier key (Shift, Ctrl, Alt, Win).
bool IsModifierVk(WORD vk);

// Returns the canonical modifier VK for a given extended modifier
// (e.g. VK_LSHIFT -> VK_SHIFT, VK_RCONTROL -> VK_CONTROL).
WORD NormalizeModifierVk(WORD vk);

// ---- Low-level inject helpers ------------------------------------------

// Press + release a single key (optionally extended).
bool InjectKey(WORD vk, bool extended, DWORD extraFlags = 0);

// Press+release a chord: press modifiers, press vk, release vk, release modifiers.
bool InjectKeyCombo(const std::vector<WORD>& modifiers, WORD vk, bool extended = false);

// Type a Unicode string using KEYEVENTF_UNICODE.
// interKeyDelayMs: delay between each character (default 0 for speed).
bool InjectText(const std::wstring& text, DWORD interKeyDelayMs = 0);
