#include "KeyboardUtils.h"
#include "WinHelpers.h"
#include <sstream>
#include <algorithm>
#include <cctype>

// ---------------------------------------------------------------------------
// VK name table
// ---------------------------------------------------------------------------
namespace {

struct VkEntry { WORD vk; const wchar_t* name; };

static const VkEntry kVkTable[] = {
    { VK_LBUTTON,   L"LButton"    }, { VK_RBUTTON,   L"RButton"    },
    { VK_CANCEL,    L"Cancel"     }, { VK_MBUTTON,   L"MButton"    },
    { VK_BACK,      L"Back"       }, { VK_TAB,       L"Tab"        },
    { VK_CLEAR,     L"Clear"      }, { VK_RETURN,    L"Return"     },
    { VK_SHIFT,     L"Shift"      }, { VK_CONTROL,   L"Control"    },
    { VK_MENU,      L"Alt"        }, { VK_PAUSE,     L"Pause"      },
    { VK_CAPITAL,   L"CapsLock"   }, { VK_ESCAPE,    L"Escape"     },
    { VK_SPACE,     L"Space"      }, { VK_PRIOR,     L"PageUp"     },
    { VK_NEXT,      L"PageDown"   }, { VK_END,       L"End"        },
    { VK_HOME,      L"Home"       }, { VK_LEFT,      L"Left"       },
    { VK_UP,        L"Up"         }, { VK_RIGHT,     L"Right"      },
    { VK_DOWN,      L"Down"       }, { VK_SELECT,    L"Select"     },
    { VK_PRINT,     L"Print"      }, { VK_EXECUTE,   L"Execute"    },
    { VK_SNAPSHOT,  L"PrintScr"   }, { VK_INSERT,    L"Insert"     },
    { VK_DELETE,    L"Delete"     }, { VK_HELP,      L"Help"       },
    // 0-9 (VK codes == ASCII)
    { 0x30, L"0" }, { 0x31, L"1" }, { 0x32, L"2" }, { 0x33, L"3" },
    { 0x34, L"4" }, { 0x35, L"5" }, { 0x36, L"6" }, { 0x37, L"7" },
    { 0x38, L"8" }, { 0x39, L"9" },
    // A-Z
    { 0x41, L"A" }, { 0x42, L"B" }, { 0x43, L"C" }, { 0x44, L"D" },
    { 0x45, L"E" }, { 0x46, L"F" }, { 0x47, L"G" }, { 0x48, L"H" },
    { 0x49, L"I" }, { 0x4A, L"J" }, { 0x4B, L"K" }, { 0x4C, L"L" },
    { 0x4D, L"M" }, { 0x4E, L"N" }, { 0x4F, L"O" }, { 0x50, L"P" },
    { 0x51, L"Q" }, { 0x52, L"R" }, { 0x53, L"S" }, { 0x54, L"T" },
    { 0x55, L"U" }, { 0x56, L"V" }, { 0x57, L"W" }, { 0x58, L"X" },
    { 0x59, L"Y" }, { 0x5A, L"Z" },
    // LWIN/RWIN
    { VK_LWIN,  L"LWin"  }, { VK_RWIN,    L"RWin"    },
    { VK_APPS,  L"Apps"  },
    // Numpad
    { VK_NUMPAD0, L"Num0" }, { VK_NUMPAD1, L"Num1" },
    { VK_NUMPAD2, L"Num2" }, { VK_NUMPAD3, L"Num3" },
    { VK_NUMPAD4, L"Num4" }, { VK_NUMPAD5, L"Num5" },
    { VK_NUMPAD6, L"Num6" }, { VK_NUMPAD7, L"Num7" },
    { VK_NUMPAD8, L"Num8" }, { VK_NUMPAD9, L"Num9" },
    { VK_MULTIPLY, L"NumMul"  }, { VK_ADD,      L"NumAdd"  },
    { VK_SEPARATOR,L"NumSep"  }, { VK_SUBTRACT, L"NumSub"  },
    { VK_DECIMAL,  L"NumDot"  }, { VK_DIVIDE,   L"NumDiv"  },
    // F-keys
    { VK_F1,  L"F1"  }, { VK_F2,  L"F2"  }, { VK_F3,  L"F3"  },
    { VK_F4,  L"F4"  }, { VK_F5,  L"F5"  }, { VK_F6,  L"F6"  },
    { VK_F7,  L"F7"  }, { VK_F8,  L"F8"  }, { VK_F9,  L"F9"  },
    { VK_F10, L"F10" }, { VK_F11, L"F11" }, { VK_F12, L"F12" },
    { VK_F13, L"F13" }, { VK_F14, L"F14" }, { VK_F15, L"F15" },
    { VK_F16, L"F16" }, { VK_F17, L"F17" }, { VK_F18, L"F18" },
    { VK_F19, L"F19" }, { VK_F20, L"F20" }, { VK_F21, L"F21" },
    { VK_F22, L"F22" }, { VK_F23, L"F23" }, { VK_F24, L"F24" },
    // Misc
    { VK_NUMLOCK,  L"NumLock"  }, { VK_SCROLL,    L"ScrollLock" },
    { VK_LSHIFT,   L"LShift"   }, { VK_RSHIFT,    L"RShift"    },
    { VK_LCONTROL, L"LControl" }, { VK_RCONTROL,  L"RControl"  },
    { VK_LMENU,    L"LAlt"     }, { VK_RMENU,     L"RAlt"      },
    { VK_OEM_1,    L"OEM1"     }, { VK_OEM_PLUS,  L"OEMPlus"   },
    { VK_OEM_COMMA,L"OEMComma" }, { VK_OEM_MINUS, L"OEMMinus"  },
    { VK_OEM_PERIOD,L"OEMPeriod"},{ VK_OEM_2,     L"OEM2"      },
    { VK_OEM_3,    L"OEM3"     }, { VK_OEM_4,     L"OEM4"      },
    { VK_OEM_5,    L"OEM5"     }, { VK_OEM_6,     L"OEM6"      },
    { VK_OEM_7,    L"OEM7"     }, { VK_OEM_8,     L"OEM8"      },
};

} // namespace

std::wstring VkToName(WORD vk) {
    for (const auto& e : kVkTable)
        if (e.vk == vk) return e.name;
    // Fallback: hex
    wchar_t buf[16]{};
    _snwprintf_s(buf, std::size(buf), _TRUNCATE, L"0x%02X", (unsigned)vk);
    return buf;
}

WORD NameToVk(const std::wstring& name) {
    if (name.empty()) return 0;
    // hex / decimal numeric literal
    if (name.size() >= 3 && name[0]==L'0' && (name[1]==L'x'||name[1]==L'X')) {
        return static_cast<WORD>(std::wcstoul(name.c_str(), nullptr, 16));
    }
    bool allDigit = true;
    for (wchar_t c : name) if (!iswdigit(c)) { allDigit=false; break; }
    if (allDigit) return static_cast<WORD>(_wtoi(name.c_str()));

    for (const auto& e : kVkTable)
        if (_wcsicmp(e.name, name.c_str()) == 0) return e.vk;
    return 0;
}

std::wstring ModifiersToString(const std::vector<WORD>& mods) {
    std::wstring s;
    for (size_t i=0; i<mods.size(); ++i) {
        if (i) s += L',';
        s += VkToName(mods[i]);
    }
    return s;
}

std::vector<WORD> StringToModifiers(const std::wstring& s) {
    std::vector<WORD> out;
    if (s.empty()) return out;
    std::wistringstream ss(s);
    std::wstring tok;
    while (std::getline(ss, tok, L',')) {
        // Trim whitespace
        while (!tok.empty() && iswspace(tok.front())) tok.erase(tok.begin());
        while (!tok.empty() && iswspace(tok.back()))  tok.pop_back();
        WORD vk = NameToVk(tok);
        if (vk) out.push_back(vk);
    }
    return out;
}

bool IsModifierVk(WORD vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
        return true;
    }
    return false;
}

WORD NormalizeModifierVk(WORD vk) {
    switch (vk) {
    case VK_LSHIFT:   case VK_RSHIFT:   return VK_SHIFT;
    case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
    case VK_LMENU:    case VK_RMENU:    return VK_MENU;
    default: return vk;
    }
}

// ---------------------------------------------------------------------------
// Injection helpers
// ---------------------------------------------------------------------------

static WORD AutoScanCode(WORD vk) {
    return static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
}

bool InjectKey(WORD vk, bool extended, DWORD extraFlags) {
    if (!vk) return false;
    const WORD sc = AutoScanCode(vk);
    const DWORD downFlags = (extended ? KEYEVENTF_EXTENDEDKEY : 0) | extraFlags;
    const DWORD upFlags   = downFlags | KEYEVENTF_KEYUP;

    INPUT in[2]{};
    in[0].type        = INPUT_KEYBOARD;
    in[0].ki.wVk      = vk;
    in[0].ki.wScan    = sc;
    in[0].ki.dwFlags  = downFlags;

    in[1].type        = INPUT_KEYBOARD;
    in[1].ki.wVk      = vk;
    in[1].ki.wScan    = sc;
    in[1].ki.dwFlags  = upFlags;

    return SendInput(2, in, sizeof(INPUT)) == 2;
}

bool InjectKeyCombo(const std::vector<WORD>& modifiers, WORD vk, bool extended) {
    const size_t modCount = modifiers.size();
    const size_t total    = (modCount + 1) * 2; // press + release for each
    std::vector<INPUT> in(total);
    size_t idx = 0;

    // Press modifiers
    for (WORD mod : modifiers) {
        in[idx].type       = INPUT_KEYBOARD;
        in[idx].ki.wVk     = mod;
        in[idx].ki.wScan   = AutoScanCode(mod);
        in[idx].ki.dwFlags = 0;
        ++idx;
    }
    // Press main key
    {
        in[idx].type       = INPUT_KEYBOARD;
        in[idx].ki.wVk     = vk;
        in[idx].ki.wScan   = AutoScanCode(vk);
        in[idx].ki.dwFlags = extended ? KEYEVENTF_EXTENDEDKEY : 0;
        ++idx;
    }
    // Release main key
    {
        in[idx].type       = INPUT_KEYBOARD;
        in[idx].ki.wVk     = vk;
        in[idx].ki.wScan   = AutoScanCode(vk);
        in[idx].ki.dwFlags = (extended ? KEYEVENTF_EXTENDEDKEY : 0) | KEYEVENTF_KEYUP;
        ++idx;
    }
    // Release modifiers (in reverse order)
    for (int i = static_cast<int>(modCount) - 1; i >= 0; --i) {
        in[idx].type       = INPUT_KEYBOARD;
        in[idx].ki.wVk     = modifiers[i];
        in[idx].ki.wScan   = AutoScanCode(modifiers[i]);
        in[idx].ki.dwFlags = KEYEVENTF_KEYUP;
        ++idx;
    }

    return SendInput(static_cast<UINT>(total), in.data(), sizeof(INPUT)) == static_cast<UINT>(total);
}

bool InjectText(const std::wstring& text, DWORD interKeyDelayMs) {
    if (text.empty()) return true;
    bool ok = true;
    for (wchar_t ch : text) {
        INPUT in[2]{};
        in[0].type        = INPUT_KEYBOARD;
        in[0].ki.wScan    = ch;
        in[0].ki.dwFlags  = KEYEVENTF_UNICODE;
        in[1].type        = INPUT_KEYBOARD;
        in[1].ki.wScan    = ch;
        in[1].ki.dwFlags  = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        if (SendInput(2, in, sizeof(INPUT)) != 2) ok = false;
        if (interKeyDelayMs) ::Sleep(interKeyDelayMs);
    }
    return ok;
}
