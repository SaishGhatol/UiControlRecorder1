#include "ScriptSerializer.h"
#include "WinHelpers.h"
#include "KeyboardUtils.h"
#include <fstream>
#include <sstream>

static constexpr const char* UTF8_BOM = "\xEF\xBB\xBF";

// ---------------------------------------------------------------------------
// ActionType serialisation
// ---------------------------------------------------------------------------
static std::wstring ActionTypeToString(ActionType t) {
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
    default:                      return L"LeftClick";
    }
}

static ActionType StringToActionType(const std::wstring& s) {
    if (s == L"LeftClick")   return ActionType::LeftClick;
    if (s == L"RightClick")  return ActionType::RightClick;
    if (s == L"DoubleClick") return ActionType::DoubleClick;
    if (s == L"ScrollUp")    return ActionType::ScrollUp;
    if (s == L"ScrollDown")  return ActionType::ScrollDown;
    if (s == L"KeyDown")     return ActionType::KeyDown;
    if (s == L"KeyUp")       return ActionType::KeyUp;
    if (s == L"TypeText")    return ActionType::TypeText;
    if (s == L"KeyCombo")    return ActionType::KeyCombo;
    return ActionType::LeftClick;
}

static bool IsKeyboardType(ActionType t) {
    return t == ActionType::KeyDown || t == ActionType::KeyUp
        || t == ActionType::TypeText || t == ActionType::KeyCombo;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static void WriteKvU8(std::ofstream& out,
                      const std::wstring& key,
                      const std::wstring& value) {
    out << WstrToUtf8(key) << '=' << WstrToUtf8(Escape(value)) << '\n';
}

static std::wstring RectToString(const RECT& rc) {
    return std::to_wstring(rc.left) + L"," + std::to_wstring(rc.top)   + L"," +
           std::to_wstring(rc.right)+ L"," + std::to_wstring(rc.bottom);
}
static RECT ParseRect(const std::wstring& s) {
    RECT rc{};
    const auto p = Split(s, L',');
    if (p.size() == 4) {
        rc.left   = _wtoi(p[0].c_str());
        rc.top    = _wtoi(p[1].c_str());
        rc.right  = _wtoi(p[2].c_str());
        rc.bottom = _wtoi(p[3].c_str());
    }
    return rc;
}

static std::wstring PointToString(const POINT& pt) {
    return std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y);
}
static POINT ParsePoint(const std::wstring& s) {
    POINT pt{};
    const auto p = Split(s, L',');
    if (p.size() == 2) { pt.x = _wtoi(p[0].c_str()); pt.y = _wtoi(p[1].c_str()); }
    return pt;
}

// ---------------------------------------------------------------------------
// Save
// ---------------------------------------------------------------------------
bool ScriptSerializer::Save(const std::wstring& path,
                             const std::vector<Step>& steps) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    out << UTF8_BOM;
    out << "UIR|5\n";   // version 5 = keyboard support added
    out << "count=" << steps.size() << '\n';

    for (const auto& s : steps) {
        out << "[STEP]\n";
        WriteKvU8(out, L"type", ActionTypeToString(s.type));
        WriteKvU8(out, L"elementImagePath", s.target.elementImagePath);
        WriteKvU8(out, L"windowImagePath", s.target.windowImagePath);
        WriteKvU8(out, L"clickImagePath", s.target.clickImagePath);
        WriteKvU8(out, L"fullScreenImagePath", s.target.fullScreenImagePath);

        if (IsKeyboardType(s.type)) {
            // --- Keyboard step ---
            WriteKvU8(out, L"vkCode",     std::to_wstring(s.key.vkCode));
            WriteKvU8(out, L"vkName",     VkToName(s.key.vkCode));
            WriteKvU8(out, L"scanCode",   std::to_wstring(s.key.scanCode));
            WriteKvU8(out, L"extended",   s.key.extended  ? L"1" : L"0");
            WriteKvU8(out, L"isKeyUp",    s.key.isKeyUp   ? L"1" : L"0");
            WriteKvU8(out, L"modifiers",  ModifiersToString(s.key.modifiers));
            WriteKvU8(out, L"text",       s.key.text);
            WriteKvU8(out, L"postDelay",  std::to_wstring(s.key.postDelayMs));
            // Also persist the focused window identity for context
            WriteKvU8(out, L"windowTitle", s.target.windowTitle);
            WriteKvU8(out, L"windowClass", s.target.windowClass);
            WriteKvU8(out, L"processName", s.target.processName);
            out << "pid=" << s.target.pid << '\n';
        } else {
            // --- Mouse step ---
            WriteKvU8(out, L"windowTitle",         s.target.windowTitle);
            WriteKvU8(out, L"windowClass",         s.target.windowClass);
            WriteKvU8(out, L"processName",         s.target.processName);
            WriteKvU8(out, L"automationId",        s.target.automationId);
            WriteKvU8(out, L"name",                s.target.name);
            WriteKvU8(out, L"className",           s.target.className);
            WriteKvU8(out, L"controlType",         s.target.controlType);
            WriteKvU8(out, L"xPath",               s.target.xPath);
            out << "pid=" << s.target.pid << '\n';
            WriteKvU8(out, L"screenRect",          RectToString(s.target.screenRect));
            WriteKvU8(out, L"windowRelativeRect",  RectToString(s.target.windowRelativeRect));
            WriteKvU8(out, L"clickPointScreen",    PointToString(s.target.clickPointScreen));
            WriteKvU8(out, L"clickPointWindow",    PointToString(s.target.clickPointWindow));
            WriteKvU8(out, L"clickOffset",         PointToString(s.target.clickOffset));
            WriteKvU8(out, L"clickAnchorX",        DoubleToWstr(s.target.clickAnchorX));
            WriteKvU8(out, L"clickAnchorY",        DoubleToWstr(s.target.clickAnchorY));
            if (s.type == ActionType::ScrollUp || s.type == ActionType::ScrollDown) {
                out << "wheelDelta=" << s.wheelDelta << '\n';
                out << "wheelSteps=" << s.wheelSteps << '\n';
            }
            std::wstring chain;
            for (size_t j = 0; j < s.target.parentChain.size(); ++j) {
                if (j) chain += L"|";
                chain += Escape(s.target.parentChain[j]);
            }
            out << "parentChain=" << WstrToUtf8(chain) << '\n';
        }
        out << "[/STEP]\n";
    }
    return out.good();
}

// ---------------------------------------------------------------------------
// Load  (backward-compatible with UIR|3, UIR|4 and UIR|5)
// ---------------------------------------------------------------------------
bool ScriptSerializer::Load(const std::wstring& path, std::vector<Step>& steps) {
    steps.clear();

    std::ifstream in(path, std::ios::binary);
    if (!in) return false;

    std::string raw((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    if (raw.empty()) return false;

    // Strip UTF-8 BOM
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF)
        raw.erase(0, 3);

    std::istringstream ss(raw);
    std::string lineU8;
    Step current{};
    bool inStep = false;

    auto parseLine = [&](const std::wstring& line) {
        if (line == L"[STEP]")  { current = Step{}; inStep = true;  return; }
        if (line == L"[/STEP]") {
            if (inStep) {
                if (current.target.elementImagePath.empty())
                    current.target.elementImagePath = current.target.clickImagePath;
                if (current.target.windowImagePath.empty())
                    current.target.windowImagePath  = current.target.fullScreenImagePath;
                steps.push_back(current);
            }
            inStep = false;
            return;
        }
        if (!inStep) return;

        const auto eq = line.find(L'=');
        if (eq == std::wstring::npos) return;
        const std::wstring key   = line.substr(0, eq);
        const std::wstring value = Unescape(line.substr(eq + 1));

        // ---- common ----
        if      (key == L"type")               current.type = StringToActionType(value);
        else if (key == L"windowTitle")         current.target.windowTitle        = value;
        else if (key == L"windowClass")         current.target.windowClass        = value;
        else if (key == L"processName")         current.target.processName        = value;
        else if (key == L"pid")                 current.target.pid = static_cast<DWORD>(_wtoi(value.c_str()));
        // ---- mouse ----
        else if (key == L"automationId")        current.target.automationId       = value;
        else if (key == L"name")                current.target.name               = value;
        else if (key == L"className")           current.target.className          = value;
        else if (key == L"controlType")         current.target.controlType        = value;
        else if (key == L"clickImagePath")      current.target.clickImagePath     = value;
        else if (key == L"fullScreenImagePath") current.target.fullScreenImagePath= value;
        else if (key == L"elementImagePath")    current.target.elementImagePath   = value;
        else if (key == L"windowImagePath")     current.target.windowImagePath    = value;
        else if (key == L"xPath")               current.target.xPath              = value;
        else if (key == L"fallbackImagePath")   current.target.clickImagePath     = value;
        else if (key == L"screenRect")          current.target.screenRect         = ParseRect(value);
        else if (key == L"windowRelativeRect")  current.target.windowRelativeRect = ParseRect(value);
        else if (key == L"clickPointScreen")    current.target.clickPointScreen   = ParsePoint(value);
        else if (key == L"clickPointWindow")    current.target.clickPointWindow   = ParsePoint(value);
        else if (key == L"clickOffset")         current.target.clickOffset        = ParsePoint(value);
        else if (key == L"clickAnchorX")        current.target.clickAnchorX       = _wtof(value.c_str());
        else if (key == L"clickAnchorY")        current.target.clickAnchorY       = _wtof(value.c_str());
        else if (key == L"wheelDelta")          current.wheelDelta                = _wtoi(value.c_str());
        else if (key == L"wheelSteps")          current.wheelSteps                = _wtoi(value.c_str());
        else if (key == L"parentChain") {
            current.target.parentChain.clear();
            for (auto& p : Split(value, L'|'))
                if (!p.empty()) current.target.parentChain.push_back(Unescape(p));
        }
        // ---- keyboard ----
        else if (key == L"vkCode")    current.key.vkCode     = static_cast<WORD>(_wtoi(value.c_str()));
        else if (key == L"vkName") {
            // vkName takes priority over numeric vkCode only if vkCode not yet set
            if (current.key.vkCode == 0) {
                WORD vk = NameToVk(value);
                if (vk) current.key.vkCode = vk;
            }
        }
        else if (key == L"scanCode")  current.key.scanCode   = static_cast<WORD>(_wtoi(value.c_str()));
        else if (key == L"extended")  current.key.extended   = (value == L"1");
        else if (key == L"isKeyUp")   current.key.isKeyUp    = (value == L"1");
        else if (key == L"modifiers") current.key.modifiers  = StringToModifiers(value);
        else if (key == L"text")      current.key.text       = value;
        else if (key == L"postDelay") current.key.postDelayMs= static_cast<DWORD>(_wtoi(value.c_str()));
    };

    while (std::getline(ss, lineU8)) {
        if (!lineU8.empty() && lineU8.back() == '\r') lineU8.pop_back();
        if (lineU8.empty()) continue;
        const std::wstring line = Trim(Utf8ToWstr(lineU8));
        if (!line.empty()) parseLine(line);
    }
    return true;
}
